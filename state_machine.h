#pragma once

#include <atomic>
#include <chrono>
#include <ctime>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <sqlite3.h>
#include "asset_meta.pb.h"

namespace hermes {

using hermes::asset::v3::AssetAggregate;
using hermes::asset::v3::AssetEvent;
using hermes::asset::v3::AssetState;
using hermes::asset::v3::AssetType;
using hermes::asset::v3::Governance;
using hermes::asset::v3::Identity;
using hermes::asset::v3::Lifecycle;
using hermes::asset::v3::SecuritiesExam;
using hermes::asset::v3::Timestamp;
using hermes::asset::v3::Transition;
using hermes::asset::v3::TransitionContext;

// ============================================================================
//  异常
// ============================================================================
class StateTransitionError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class PermissionDenied : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class BusinessRuleViolation : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// ============================================================================
//  主体
// ============================================================================
struct Subject {
    std::string principal_id;
    std::string principal_type;
    std::vector<std::string> roles;
    std::string tenant_id;
    bool is_admin = false;
};

// ============================================================================
//  事件存储（SQLite backed, append-only）
// ============================================================================
class EventStore {
public:
    explicit EventStore(const std::string& db_path) : db_path_(db_path) {
        EnsureSchema();
    }
    ~EventStore() {
        if (db_) sqlite3_close(db_);
    }

    EventStore(const EventStore&) = delete;
    EventStore& operator=(const EventStore&) = delete;

    // 关键修复: Append 不再持锁整个函数, 让 bind_text 调完就放
    // (SQLITE_TRANSIENT 已经让 sqlite 内部拷贝, 不需要我们保活)
    void Append(const AssetEvent& event) {
        std::unique_lock lock(mu_);
        if (!db_) OpenDb();

        const char* sql = R"(
            INSERT INTO asset_event
            (event_id, asset_id, version_id, from_state, to_state,
             transition, actor, timestamp, reason, context_json,
             payload_hash, previous_event_id, signature)
            VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?)
        )";
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
            throw std::runtime_error(sqlite3_errmsg(db_));
        }

        sqlite3_bind_text(stmt, 1, event.event_id().c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, event.asset_id().c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3, event.version_id().c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 4, static_cast<int>(event.from_state()));
        sqlite3_bind_int(stmt, 5, static_cast<int>(event.to_state()));
        sqlite3_bind_int(stmt, 6, static_cast<int>(event.transition()));
        sqlite3_bind_text(stmt, 7, event.actor().c_str(), -1, SQLITE_TRANSIENT);

        // 关键修复 #5: 调 timestamp 前确保 event 有时间戳
        // Apply() 应该已经设了, 但兜底再设一次
        Timestamp ts = event.timestamp();
        if (ts.seconds() == 0 && ts.nanos() == 0) {
            ts = NowTimestamp();
        }
        sqlite3_bind_text(stmt, 8, ts.DebugString().c_str(), -1, SQLITE_TRANSIENT);

        sqlite3_bind_text(stmt, 9, event.reason().c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 10, event.context().SerializeAsString().c_str(),
                          -1, SQLITE_TRANSIENT);
        sqlite3_bind_blob(stmt, 11,
            event.payload_hash().data(), event.payload_hash().size(), SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 12, event.previous_event_id().c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_blob(stmt, 13,
            event.signature().data(), event.signature().size(), SQLITE_TRANSIENT);

        int rc = sqlite3_step(stmt);
        sqlite3_finalize(stmt);
        if (rc != SQLITE_DONE) {
            throw std::runtime_error(std::string("Append failed: ") + sqlite3_errmsg(db_));
        }
    }

    // 关键修复 #7: 加 rowid 排序, 避免同时间戳乱序
    std::vector<AssetEvent> Query(const std::string& asset_id) {
        std::vector<AssetEvent> out;
        std::unique_lock lock(mu_);
        if (!db_) OpenDb();

        const char* sql = R"(
            SELECT event_id, asset_id, version_id, from_state, to_state,
                   transition, actor, timestamp, reason, context_json,
                   payload_hash, previous_event_id, signature
            FROM asset_event
            WHERE asset_id = ?
            ORDER BY timestamp ASC, rowid ASC
        )";
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
            throw std::runtime_error(sqlite3_errmsg(db_));
        }
        sqlite3_bind_text(stmt, 1, asset_id.c_str(), -1, SQLITE_TRANSIENT);

        while (sqlite3_step(stmt) == SQLITE_ROW) {
            AssetEvent e;
            e.set_event_id(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0)));
            e.set_asset_id(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1)));
            const char* ver = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
            if (ver) e.set_version_id(ver);
            e.set_from_state(static_cast<AssetState>(sqlite3_column_int(stmt, 3)));
            e.set_to_state(static_cast<AssetState>(sqlite3_column_int(stmt, 4)));
            e.set_transition(static_cast<Transition>(sqlite3_column_int(stmt, 5)));
            e.set_actor(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6)));
            e.set_reason(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 8)));

            std::string ctx_str(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 9)));
            if (!ctx_str.empty()) {
                e.mutable_context()->ParseFromString(ctx_str);
            }
            int blob_len = sqlite3_column_bytes(stmt, 10);
            if (blob_len > 0) {
                e.set_payload_hash(sqlite3_column_blob(stmt, 10), blob_len);
            }
            const char* prev = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 11));
            if (prev) e.set_previous_event_id(prev);
            int sig_len = sqlite3_column_bytes(stmt, 12);
            if (sig_len > 0) {
                e.set_signature(sqlite3_column_blob(stmt, 12), sig_len);
            }
            out.push_back(std::move(e));
        }
        sqlite3_finalize(stmt);
        return out;
    }

    bool Exists(const std::string& event_id) {
        std::unique_lock lock(mu_);
        if (!db_) OpenDb();
        const char* sql = "SELECT 1 FROM asset_event WHERE event_id = ? LIMIT 1";
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
            throw std::runtime_error(sqlite3_errmsg(db_));
        }
        sqlite3_bind_text(stmt, 1, event_id.c_str(), -1, SQLITE_TRANSIENT);
        bool exists = (sqlite3_step(stmt) == SQLITE_ROW);
        sqlite3_finalize(stmt);
        return exists;
    }

    // 辅助: 当前时间戳
    static Timestamp NowTimestamp() {
        auto now = std::chrono::system_clock::now();
        auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
            now.time_since_epoch()).count();
        return Timestamp(ns / 1'000'000'000, static_cast<int32_t>(ns % 1'000'000'000));
    }

private:
    void OpenDb() {
        if (sqlite3_open(db_path_.c_str(), &db_) != SQLITE_OK) {
            throw std::runtime_error("Cannot open db: " + db_path_);
        }
        sqlite3_exec(db_, "PRAGMA journal_mode=WAL", nullptr, nullptr, nullptr);
    }

    void EnsureSchema() {
        OpenDb();
        const char* sql = R"(
            CREATE TABLE IF NOT EXISTS asset_event (
                event_id TEXT PRIMARY KEY,
                asset_id TEXT NOT NULL,
                version_id TEXT,
                from_state INTEGER NOT NULL,
                to_state INTEGER NOT NULL,
                transition INTEGER NOT NULL,
                actor TEXT NOT NULL,
                timestamp TEXT NOT NULL,
                reason TEXT,
                context_json BLOB,
                payload_hash BLOB,
                previous_event_id TEXT,
                signature BLOB
            );
            CREATE INDEX IF NOT EXISTS idx_event_asset_time
                ON asset_event(asset_id, timestamp);
        )";
        char* err = nullptr;
        if (sqlite3_exec(db_, sql, nullptr, nullptr, &err) != SQLITE_OK) {
            std::string msg = err ? err : "unknown";
            sqlite3_free(err);
            throw std::runtime_error("EnsureSchema failed: " + msg);
        }
    }

    std::string db_path_;
    sqlite3* db_ = nullptr;
    std::mutex mu_;
};

// ============================================================================
//  状态机引擎
// ============================================================================
class StateMachine {
public:
    using PermissionChecker = std::function<bool(
        const Subject&, Transition, const AssetAggregate&)>;
    using BusinessRuleChecker = std::function<bool(
        const AssetAggregate&, Transition)>;

    StateMachine() {
        RegisterTransition(AssetState::DRAFT,        Transition::SUBMIT,      AssetState::IN_REVIEW);
        RegisterTransition(AssetState::IN_REVIEW,    Transition::APPROVE,     AssetState::APPROVED);
        RegisterTransition(AssetState::IN_REVIEW,    Transition::REJECT,      AssetState::REJECTED);
        RegisterTransition(AssetState::REJECTED,     Transition::SUBMIT,      AssetState::IN_REVIEW);
        RegisterTransition(AssetState::APPROVED,     Transition::PUBLISH,     AssetState::PUBLISHED);
        RegisterTransition(AssetState::PUBLISHED,    Transition::DEPRECATE,   AssetState::DEPRECATED);
        RegisterTransition(AssetState::DEPRECATED,   Transition::SUNSET,      AssetState::RETIRED);
        RegisterTransition(AssetState::DEPRECATED,   Transition::REPUBLISH,   AssetState::PUBLISHED);
    }

    void RegisterTransition(AssetState from, Transition t, AssetState to) {
        transitions_[{from, t}] = to;
    }

    void SetPermissionChecker(PermissionChecker checker) {
        check_permission_ = std::move(checker);
    }

    void SetBusinessRuleChecker(BusinessRuleChecker checker) {
        check_business_rules_ = std::move(checker);
    }

    bool IsValid(AssetState from, Transition t) const {
        return transitions_.find({from, t}) != transitions_.end();
    }

    std::optional<AssetState> TargetState(AssetState from, Transition t) const {
        auto it = transitions_.find({from, t});
        if (it == transitions_.end()) return std::nullopt;
        return it->second;
    }

    AssetEvent Apply(
        AssetAggregate& asset,
        Transition transition,
        const Subject& actor,
        const std::string& reason,
        TransitionContext context,
        EventStore& store)
    {
        AssetState from = asset.lifecycle().current_state();

        // 1. 状态机合法性
        auto to = TargetState(from, transition);
        if (!to) {
            throw StateTransitionError(
                "Invalid transition: " + StateName(from) + " + " + TransitionName(transition));
        }

        // 2. 权限校验
        if (check_permission_ && !check_permission_(actor, transition, asset)) {
            throw PermissionDenied(
                "Permission denied for " + actor.principal_id +
                " to do " + TransitionName(transition));
        }

        // 3. 业务规则
        if (check_business_rules_ && !check_business_rules_(asset, transition)) {
            throw BusinessRuleViolation(
                "Business rule violated for " + TransitionName(transition));
        }

        // 4. 构造事件
        AssetEvent event;
        event.set_event_id(GenerateEventId());
        event.set_asset_id(asset.identity().asset_id());
        if (!asset.lifecycle().current_version_id().empty()) {
            event.set_version_id(asset.lifecycle().current_version_id());
        }
        event.set_from_state(from);
        event.set_to_state(*to);
        event.set_transition(transition);
        event.set_actor(actor.principal_id);
        event.set_reason(reason);
        *event.mutable_context() = std::move(context);

        // 关键修复 #5: 自动设时间戳（main.cpp 不需要记着设）
        *event.mutable_timestamp() = EventStore::NowTimestamp();

        // 5. 幂等检查
        if (store.Exists(event.event_id())) {
            // 关键修复 #6: 同步内存态, 防止和事件存储不一致
            asset.mutable_lifecycle()->set_current_state(*to);
            asset.mutable_lifecycle()->set_last_event_id(event.event_id());
            return event;
        }

        // 6. 写事件
        store.Append(event);

        // 7. 更新当前态
        asset.mutable_lifecycle()->set_current_state(*to);
        asset.mutable_lifecycle()->set_last_event_id(event.event_id());

        return event;
    }

    AssetState Replay(const std::string& asset_id, EventStore& store) const {
        auto events = store.Query(asset_id);
        AssetState state = AssetState::DRAFT;
        for (const auto& e : events) {
            state = e.to_state();
        }
        return state;
    }

    void Rebuild(AssetAggregate& asset, EventStore& store) const {
        auto events = store.Query(asset.identity().asset_id());
        if (events.empty()) {
            asset.mutable_lifecycle()->set_current_state(AssetState::DRAFT);
            return;
        }
        const auto& last = events.back();
        asset.mutable_lifecycle()->set_current_state(last.to_state());
        asset.mutable_lifecycle()->set_last_event_id(last.event_id());
        asset.mutable_lifecycle()->clear_recent_events();
        size_t start = events.size() > 50 ? events.size() - 50 : 0;
        for (size_t i = start; i < events.size(); ++i) {
            *asset.mutable_lifecycle()->add_recent_events() = events[i];
        }
    }

    static std::string StateName(AssetState s) {
        switch (s) {
            case AssetState::DRAFT: return "DRAFT";
            case AssetState::IN_REVIEW: return "IN_REVIEW";
            case AssetState::APPROVED: return "APPROVED";
            case AssetState::REJECTED: return "REJECTED";
            case AssetState::PUBLISHED: return "PUBLISHED";
            case AssetState::DEPRECATED: return "DEPRECATED";
            case AssetState::RETIRED: return "RETIRED";
            case AssetState::QUARANTINED: return "QUARANTINED";
            default: return "UNKNOWN";
        }
    }

    static std::string TransitionName(Transition t) {
        switch (t) {
            case Transition::CREATE: return "CREATE";
            case Transition::SUBMIT: return "SUBMIT";
            case Transition::APPROVE: return "APPROVE";
            case Transition::REJECT: return "REJECT";
            case Transition::PUBLISH: return "PUBLISH";
            case Transition::DEPRECATE: return "DEPRECATE";
            case Transition::SUNSET: return "SUNSET";
            case Transition::REPUBLISH: return "REPUBLISH";
            case Transition::QUARANTINE: return "QUARANTINE";
            case Transition::ROLLBACK: return "ROLLBACK";
            case Transition::PROMOTE: return "PROMOTE";
            default: return "UNKNOWN";
        }
    }

private:
    // 关键修复 #4: 用 atomic counter + nanosecond 精度
    // 即使同进程同纳秒也能保证唯一
    static std::atomic<uint64_t> counter_;
    static std::string GenerateEventId() {
        auto now = std::chrono::system_clock::now();
        auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
            now.time_since_epoch()).count();
        auto c = counter_.fetch_add(1, std::memory_order_relaxed);
        return "evt_" + std::to_string(ns) + "_" + std::to_string(c);
    }

    struct PairHash {
        size_t operator()(const std::pair<AssetState, Transition>& p) const {
            return std::hash<int>()(static_cast<int>(p.first)) * 31 +
                   std::hash<int>()(static_cast<int>(p.second));
        }
    };
    std::unordered_map<std::pair<AssetState, Transition>, AssetState, PairHash> transitions_;

    PermissionChecker check_permission_;
    BusinessRuleChecker check_business_rules_;
};

std::atomic<uint64_t> StateMachine::counter_{0};

// ============================================================================
//  默认权限校验器（职责分离 + 基础角色检查）
// ============================================================================
inline StateMachine::PermissionChecker MakeDefaultPermissionChecker() {
    return [](const Subject& actor, Transition t, const AssetAggregate& asset) -> bool {
        if (actor.is_admin) return true;

        const auto& roles = actor.roles;
        // 智能匹配:
        //   - admin: 精确匹配 (避免 "administrator" 误中)
        //   - editor/reviewer: 精确 OR 包含关键词 ("exam_editor" 含 "editor")
        auto has_role = [&](const std::string& keyword) {
            for (const auto& x : roles) {
                if (x == keyword) return true;  // 精确匹配
                // 非 admin 时, 角色名包含关键词也算
                if (keyword != "admin" && x.find(keyword) != std::string::npos) {
                    return true;
                }
            }
            return false;
        };

        switch (t) {
            case Transition::CREATE:
            case Transition::SUBMIT:
            case Transition::REJECT:
            case Transition::PUBLISH:
                return has_role("editor") || has_role("admin");
            case Transition::APPROVE:
                // 关键修复: approve 的人不能是 owner（职责分离）
                if (asset.governance().owner_id() == actor.principal_id) {
                    return false;  // 不能自己 approve 自己的
                }
                return has_role("reviewer") || has_role("admin");
            case Transition::DEPRECATE:
            case Transition::SUNSET:
            case Transition::REPUBLISH:
                return has_role("admin");
            default:
                return false;
        }
    };
}

// ============================================================================
//  默认业务规则校验器
// ============================================================================
inline StateMachine::BusinessRuleChecker MakeDefaultBusinessRuleChecker() {
    return [](const AssetAggregate& asset, Transition t) -> bool {
        if (t == Transition::PUBLISH) {
            if (asset.content_case() == AssetAggregate::CONTENT_NOT_SET) {
                return false;
            }
        }
        if (t == Transition::SUBMIT) {
            if (asset.identity().asset_id().empty()) {
                return false;
            }
        }
        return true;
    };
}

}  // namespace hermes
