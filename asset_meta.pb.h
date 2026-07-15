#pragma once

#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>
namespace hermes::asset::v3 {

class ByteWriter {
public:
    void WriteU32(uint32_t v) {
        buf_.push_back(static_cast<char>(v & 0xff));
        buf_.push_back(static_cast<char>((v >> 8) & 0xff));
        buf_.push_back(static_cast<char>((v >> 16) & 0xff));
        buf_.push_back(static_cast<char>((v >> 24) & 0xff));
    }
    void WriteBool(bool v) { buf_.push_back(v ? 1 : 0); }
    void WriteString(const std::string& s) {
        WriteU32(static_cast<uint32_t>(s.size()));
        buf_.append(s);
    }
    const std::string& str() const { return buf_; }
private:
    std::string buf_;
};

class ByteReader {
public:
    ByteReader(const char* data, size_t size) : data_(data), size_(size), pos_(0) {}
    
    bool ReadU32(uint32_t* v) {
        if (pos_ + 4 > size_) return false;
        *v = (uint32_t)(uint8_t)data_[pos_]
            | ((uint32_t)(uint8_t)data_[pos_+1] << 8)
            | ((uint32_t)(uint8_t)data_[pos_+2] << 16)
            | ((uint32_t)(uint8_t)data_[pos_+3] << 24);
        pos_ += 4;
        return true;
    }
    bool ReadBool(bool* v) {
        if (pos_ + 1 > size_) return false;
        *v = data_[pos_] != 0;
        pos_ += 1;
        return true;
    }
    bool ReadString(std::string* s) {
        uint32_t len;
        if (!ReadU32(&len)) return false;
        if (pos_ + len > size_) return false;
        s->assign(data_ + pos_, len);
        pos_ += len;
        return true;
    }
private:
    const char* data_;
    size_t size_;
    size_t pos_;
};


enum class AssetState : int {
    STATE_UNSPECIFIED = 0,
    DRAFT = 1,
    IN_REVIEW = 2,
    APPROVED = 3,
    REJECTED = 4,
    PUBLISHED = 5,
    DEPRECATED = 6,
    RETIRED = 7,
    QUARANTINED = 8,
};

enum class Transition : int {
    TRANSITION_UNSPECIFIED = 0,
    CREATE = 1,
    SUBMIT = 2,
    APPROVE = 3,
    REJECT = 4,
    PUBLISH = 5,
    DEPRECATE = 6,
    SUNSET = 7,
    REPUBLISH = 8,
    QUARANTINE = 9,
    ROLLBACK = 10,
    PROMOTE = 11,
};

enum class AssetType : int {
    ASSET_TYPE_UNSPECIFIED = 0,
    SECURITIES_EXAM = 1,
    ELIMINATION_RULE = 2,
};

// 其他 enum 占位（main.cpp 没用到，但 state_machine.h 间接引用）
enum class PrincipalType : int { PRINCIPAL_TYPE_UNSPECIFIED = 0, USER = 1, TEAM = 2, SERVICE = 3 };
enum class Visibility : int   { VISIBILITY_UNSPECIFIED = 0, PRIVATE = 1, TENANT = 2, PUBLIC = 3 };
enum class DataSensitivity : int { SENSITIVITY_UNSPECIFIED = 0, PUBLIC_DATA = 1, INTERNAL = 2, CONFIDENTIAL = 3, RESTRICTED = 4 };
enum class SLAClass : int     { SLA_UNSPECIFIED = 0, CRITICAL = 1, STANDARD = 2, BEST_EFFORT = 3 };
enum class ExamType : int     { EXAM_TYPE_UNSPECIFIED = 0, SINGLE_CHOICE = 1, MULTIPLE_CHOICE = 2, TRUE_FALSE = 3, FILL_BLANK = 4, ESSAY = 5, CASE_ANALYSIS = 6 };
enum class ReleaseTag : int   { TAG_UNSPECIFIED = 0, ALPHA = 1, BETA = 2, RELEASE_CANDIDATE = 3, STABLE = 4, HOTFIX = 5, EMERGENCY = 6 };
enum class VersionRelation : int { RELATION_UNSPECIFIED = 0, MAJOR_UPGRADE = 1, MINOR_UPGRADE = 2, PATCH = 3, FORK = 4, REVERT = 5 };
enum class PromotionStatus : int { PROMOTION_STATUS_UNSPECIFIED = 0, IN_PROGRESS = 1, SUCCEEDED = 2, ROLLED_BACK = 3, FAILED = 4 };

// ============================================================================
//  Timestamp（protobuf Timestamp 的简化版）
// ============================================================================
class Timestamp {
public:
    Timestamp() = default;
    Timestamp(int64_t seconds, int32_t nanos) : seconds_(seconds), nanos_(nanos) {}
    
    // 模拟 protobuf 接口
    int64_t seconds() const { return seconds_; }
    int32_t nanos() const { return nanos_; }
    void set_seconds(int64_t v) { seconds_ = v; }
    void set_nanos(int32_t v) { nanos_ = v; }
    
    // 用于 SQLite 存储的字符串表示
    std::string DebugString() const {
        return std::to_string(seconds_) + "." + std::to_string(nanos_);
    }
    
    // 序列化（state_machine.h 用 Timestamp::DebugString()，不需要 SerializeAsString）
    std::string SerializeAsString() const {
        return DebugString();
    }
    bool ParseFromString(const std::string& s) {
        auto dot = s.find('.');
        if (dot == std::string::npos) {
            seconds_ = std::stoll(s);
            nanos_ = 0;
        } else {
            seconds_ = std::stoll(s.substr(0, dot));
            nanos_ = std::stoi(s.substr(dot + 1));
        }
        return true;
    }
    
private:
    int64_t seconds_ = 0;
    int32_t nanos_ = 0;
};

// ============================================================================
//  bytes 别名（protobuf bytes 字段）
// ============================================================================
using Bytes = std::string;

// ============================================================================
//  Identity
// ============================================================================
class Identity {
public:
    void set_asset_id(const std::string& v) { asset_id_ = v; }
    const std::string& asset_id() const { return asset_id_; }
    
    void set_asset_type(AssetType v) { asset_type_ = v; }
    AssetType asset_type() const { return asset_type_; }
    
    void set_tenant_id(const std::string& v) { tenant_id_ = v; }
    const std::string& tenant_id() const { return tenant_id_; }
    
    void set_canonical_name(const std::string& v) { canonical_name_ = v; }
    const std::string& canonical_name() const { return canonical_name_; }
    
    void set_canonical_name_hash(const Bytes& v) { canonical_name_hash_ = v; }
    const Bytes& canonical_name_hash() const { return canonical_name_hash_; }
    
    void set_created_at(const Timestamp& v) { created_at_ = v; }
    const Timestamp& created_at() const { return created_at_; }
    Timestamp* mutable_created_at() { return &created_at_; }
    
private:
    std::string asset_id_;
    AssetType asset_type_ = AssetType::ASSET_TYPE_UNSPECIFIED;
    std::string tenant_id_;
    std::string canonical_name_;
    Bytes canonical_name_hash_;
    Timestamp created_at_;
};

// ============================================================================
//  ACLEntry
// ============================================================================
class ACLEntry {
public:
    void set_principal_id(const std::string& v) { principal_id_ = v; }
    const std::string& principal_id() const { return principal_id_; }
    
    void set_principal_type(PrincipalType v) { principal_type_ = v; }
    PrincipalType principal_type() const { return principal_type_; }
    
    void add_permissions(const std::string& v) { permissions_.push_back(v); }
    const std::vector<std::string>& permissions() const { return permissions_; }
    
    void set_granted_at(const Timestamp& v) { granted_at_ = v; }
    const Timestamp& granted_at() const { return granted_at_; }
    
    void set_granted_by(const std::string& v) { granted_by_ = v; }
    const std::string& granted_by() const { return granted_by_; }
    
    void set_expires_at(const Timestamp& v) { expires_at_ = v; }
    const Timestamp& expires_at() const { return expires_at_; }
    
private:
    std::string principal_id_;
    PrincipalType principal_type_ = PrincipalType::PRINCIPAL_TYPE_UNSPECIFIED;
    std::vector<std::string> permissions_;
    Timestamp granted_at_;
    std::string granted_by_;
    Timestamp expires_at_;
};

// ============================================================================
//  Governance
// ============================================================================
class Governance {
public:
    void set_owner_id(const std::string& v) { owner_id_ = v; }
    const std::string& owner_id() const { return owner_id_; }
    
    void set_owner_type(PrincipalType v) { owner_type_ = v; }
    PrincipalType owner_type() const { return owner_type_; }
    
    // repeated string roles
    void add_roles(const std::string& v) { roles_.push_back(v); }
    std::string* add_roles() { roles_.emplace_back(); return &roles_.back(); }
    const std::vector<std::string>& roles() const { return roles_; }
    
    // repeated ACLEntry
    ACLEntry* add_acl() { acl_.emplace_back(); return &acl_.back(); }
    const std::vector<ACLEntry>& acl() const { return acl_; }
    
    void set_visibility(Visibility v) { visibility_ = v; }
    Visibility visibility() const { return visibility_; }
    
    void add_shared_tenants(const std::string& v) { shared_tenants_.push_back(v); }
    
    void set_sensitivity(DataSensitivity v) { sensitivity_ = v; }
    DataSensitivity sensitivity() const { return sensitivity_; }
    
    void set_sla_class(SLAClass v) { sla_class_ = v; }
    SLAClass sla_class() const { return sla_class_; }
    
    void add_policy_bindings(const std::string& v) { policy_bindings_.push_back(v); }
    
private:
    std::string owner_id_;
    PrincipalType owner_type_ = PrincipalType::PRINCIPAL_TYPE_UNSPECIFIED;
    std::vector<std::string> roles_;
    std::vector<ACLEntry> acl_;
    Visibility visibility_ = Visibility::VISIBILITY_UNSPECIFIED;
    std::vector<std::string> shared_tenants_;
    DataSensitivity sensitivity_ = DataSensitivity::SENSITIVITY_UNSPECIFIED;
    SLAClass sla_class_ = SLAClass::SLA_UNSPECIFIED;
    std::vector<std::string> policy_bindings_;
};

// ============================================================================
//  GateResult
// ============================================================================
class GateResult {
public:
    void set_gate_name(const std::string& v) { gate_name_ = v; }
    const std::string& gate_name() const { return gate_name_; }
    void set_passed(bool v) { passed_ = v; }
    bool passed() const { return passed_; }
    void set_evidence_ref(const std::string& v) { evidence_ref_ = v; }
    const std::string& evidence_ref() const { return evidence_ref_; }  // 修复: 加 getter
    void set_checked_by(const std::string& v) { checked_by_ = v; }
    const std::string& checked_by() const { return checked_by_; }      // 修复: 加 getter
    void set_checked_at(const Timestamp& v) { checked_at_ = v; }
    const Timestamp& checked_at() const { return checked_at_; }
    
private:
    std::string gate_name_;
    bool passed_ = false;
    std::string evidence_ref_;
    Timestamp checked_at_;
    std::string checked_by_;
};

// ============================================================================
//  TransitionContext（需要 SerializeAsString / ParseFromString）
// ============================================================================
class TransitionContext {
public:
    void set_trigger(const std::string& v) { trigger_ = v; }
    const std::string& trigger() const { return trigger_; }
    void set_from_env(const std::string& v) { from_env_ = v; }
    const std::string& from_env() const { return from_env_; }
    void set_to_env(const std::string& v) { to_env_ = v; }
    const std::string& to_env() const { return to_env_; }
    
    GateResult* add_gates() { gates_.emplace_back(); return &gates_.back(); }
    const std::vector<GateResult>& gates() const { return gates_; }
    
    void set_related_promotion_id(const std::string& v) { related_promotion_id_ = v; }
    void set_related_rollback_id(const std::string& v) { related_rollback_id_ = v; }
    
    // 序列化为字节流（手写格式）
    // 格式: 5 个 string (length-prefixed) + 1 个 u32 (gate_count) + N 个 gate
    std::string SerializeAsString() const {
        ByteWriter w;
        w.WriteString(trigger_);
        w.WriteString(from_env_);
        w.WriteString(to_env_);
        w.WriteString(related_promotion_id_);
        w.WriteString(related_rollback_id_);
        w.WriteU32(static_cast<uint32_t>(gates_.size()));
        for (const auto& g : gates_) {
            w.WriteString(g.gate_name());
            w.WriteBool(g.passed());
            w.WriteString(g.evidence_ref());
            w.WriteString(g.checked_by());
        }
        return w.str();
    }
    
    bool ParseFromString(const std::string& s) {
        if (s.empty()) return true;
        ByteReader r(s.data(), s.size());
        if (!r.ReadString(&trigger_)) return false;
        if (!r.ReadString(&from_env_)) return false;
        if (!r.ReadString(&to_env_)) return false;
        if (!r.ReadString(&related_promotion_id_)) return false;
        if (!r.ReadString(&related_rollback_id_)) return false;
        uint32_t gate_count = 0;
        if (!r.ReadU32(&gate_count)) return false;
        gates_.clear();
        for (uint32_t i = 0; i < gate_count; ++i) {
            GateResult g;
            std::string gn, ev, cb;
            bool passed = false;
            if (!r.ReadString(&gn)) return false;
            if (!r.ReadBool(&passed)) return false;
            if (!r.ReadString(&ev)) return false;
            if (!r.ReadString(&cb)) return false;
            g.set_gate_name(gn);
            g.set_passed(passed);
            g.set_evidence_ref(ev);
            g.set_checked_by(cb);
            gates_.push_back(std::move(g));
        }
        return true;
    }
    
private:
    std::string trigger_;
    std::string from_env_;
    std::string to_env_;
    std::vector<GateResult> gates_;
    std::string related_promotion_id_;
    std::string related_rollback_id_;
};

// ============================================================================
//  AssetEvent
// ============================================================================
class AssetEvent {
public:
    void set_event_id(const std::string& v) { event_id_ = v; }
    const std::string& event_id() const { return event_id_; }
    void set_asset_id(const std::string& v) { asset_id_ = v; }
    const std::string& asset_id() const { return asset_id_; }
    void set_version_id(const std::string& v) { version_id_ = v; }
    const std::string& version_id() const { return version_id_; }
    
    void set_from_state(AssetState v) { from_state_ = v; }
    AssetState from_state() const { return from_state_; }
    void set_to_state(AssetState v) { to_state_ = v; }
    AssetState to_state() const { return to_state_; }
    void set_transition(Transition v) { transition_ = v; }
    Transition transition() const { return transition_; }
    
    void set_actor(const std::string& v) { actor_ = v; }
    const std::string& actor() const { return actor_; }
    void set_timestamp(const Timestamp& v) { timestamp_ = v; }
    const Timestamp& timestamp() const { return timestamp_; }
    Timestamp* mutable_timestamp() { return &timestamp_; }
    
    void set_reason(const std::string& v) { reason_ = v; }
    const std::string& reason() const { return reason_; }
    
    TransitionContext* mutable_context() { return &context_; }
    const TransitionContext& context() const { return context_; }
    
    void set_payload_hash(const void* data, size_t size) {
        payload_hash_.assign(reinterpret_cast<const char*>(data), size);
    }
    void set_payload_hash(const Bytes& v) { payload_hash_ = v; }
    const Bytes& payload_hash() const { return payload_hash_; }
    
    void set_previous_event_id(const std::string& v) { previous_event_id_ = v; }
    const std::string& previous_event_id() const { return previous_event_id_; }
    
    void set_signature(const void* data, size_t size) {
        signature_.assign(reinterpret_cast<const char*>(data), size);
    }
    void set_signature(const Bytes& v) { signature_ = v; }
    const Bytes& signature() const { return signature_; }
    
private:
    std::string event_id_;
    std::string asset_id_;
    std::string version_id_;
    AssetState from_state_ = AssetState::STATE_UNSPECIFIED;
    AssetState to_state_ = AssetState::STATE_UNSPECIFIED;
    Transition transition_ = Transition::TRANSITION_UNSPECIFIED;
    std::string actor_;
    Timestamp timestamp_;
    std::string reason_;
    TransitionContext context_;
    Bytes payload_hash_;
    std::string previous_event_id_;
    Bytes signature_;
};

// ============================================================================
//  Lifecycle
// ============================================================================
class Lifecycle {
public:
    void set_current_state(AssetState v) { current_state_ = v; }
    AssetState current_state() const { return current_state_; }
    
    void set_last_event_id(const std::string& v) { last_event_id_ = v; }
    const std::string& last_event_id() const { return last_event_id_; }
    
    void set_current_version_id(const std::string& v) { current_version_id_ = v; }
    const std::string& current_version_id() const { return current_version_id_; }
    
    void set_current_environment(const std::string& v) { current_environment_ = v; }
    const std::string& current_environment() const { return current_environment_; }
    
    void set_scheduled_sunset_at(const Timestamp& v) { scheduled_sunset_at_ = v; }
    const Timestamp& scheduled_sunset_at() const { return scheduled_sunset_at_; }
    Timestamp* mutable_scheduled_sunset_at() { return &scheduled_sunset_at_; }
    
    void set_replacement_asset_id(const std::string& v) { replacement_asset_id_ = v; }
    const std::string& replacement_asset_id() const { return replacement_asset_id_; }
    
    void clear_recent_events() { recent_events_.clear(); }
    AssetEvent* add_recent_events() { recent_events_.emplace_back(); return &recent_events_.back(); }
    const std::vector<AssetEvent>& recent_events() const { return recent_events_; }
    
private:
    AssetState current_state_ = AssetState::DRAFT;
    std::string last_event_id_;
    std::string current_version_id_;
    std::string current_environment_;
    Timestamp scheduled_sunset_at_;
    std::string replacement_asset_id_;
    std::vector<AssetEvent> recent_events_;
};

// ============================================================================
//  ExamOption
// ============================================================================
class ExamOption {
public:
    void set_key(const std::string& v) { key_ = v; }
    const std::string& key() const { return key_; }
    void set_text(const std::string& v) { text_ = v; }
    const std::string& text() const { return text_; }
    void set_is_correct(bool v) { is_correct_ = v; }
    bool is_correct() const { return is_correct_; }
    
private:
    std::string key_;
    std::string text_;
    bool is_correct_ = false;
};

// ============================================================================
//  LegalReference（占位）
// ============================================================================
class LegalReference {
public:
    void set_law_name(const std::string& v) { law_name_ = v; }
    void set_article(const std::string& v) { article_ = v; }
    void set_paragraph(const std::string& v) { paragraph_ = v; }
    void set_excerpt(const std::string& v) { excerpt_ = v; }
    void set_law_asset_id(const std::string& v) { law_asset_id_ = v; }
    
private:
    std::string law_name_;
    std::string article_;
    std::string paragraph_;
    std::string excerpt_;
    std::string law_asset_id_;
};

// ============================================================================
//  SecuritiesExam
// ============================================================================
class SecuritiesExam {
public:
    void set_category(const std::string& v) { category_ = v; }
    const std::string& category() const { return category_; }
    
    void set_year(uint32_t v) { year_ = v; }
    uint32_t year() const { return year_; }
    
    void set_exam_type(ExamType v) { exam_type_ = v; }
    ExamType exam_type() const { return exam_type_; }
    
    void set_difficulty(uint32_t v) { difficulty_ = v; }
    uint32_t difficulty() const { return difficulty_; }
    
    void add_tags(const std::string& v) { tags_.push_back(v); }
    
    void set_stem(const std::string& v) { stem_ = v; }
    const std::string& stem() const { return stem_; }
    
    ExamOption* add_options() { options_.emplace_back(); return &options_.back(); }
    const std::vector<ExamOption>& options() const { return options_; }
    
    void set_answer(const std::string& v) { answer_ = v; }
    const std::string& answer() const { return answer_; }
    
    void set_explanation(const std::string& v) { explanation_ = v; }
    const std::string& explanation() const { return explanation_; }
    
    void set_source_textbook(const std::string& v) { source_textbook_ = v; }
    void set_source_chapter(const std::string& v) { source_chapter_ = v; }
    void set_source_page(const std::string& v) { source_page_ = v; }
    
    LegalReference* add_legal_refs() { legal_refs_.emplace_back(); return &legal_refs_.back(); }
    
private:
    std::string category_;
    uint32_t year_ = 0;
    ExamType exam_type_ = ExamType::EXAM_TYPE_UNSPECIFIED;
    uint32_t difficulty_ = 0;
    std::vector<std::string> tags_;
    std::string stem_;
    std::vector<ExamOption> options_;
    std::string answer_;
    std::string explanation_;
    std::string source_textbook_;
    std::string source_chapter_;
    std::string source_page_;
    std::vector<LegalReference> legal_refs_;
};

// ============================================================================
//  EliminationRule（占位）
// ============================================================================
class RuleTrigger {
public:
    void set_event(const std::string& v) { event_ = v; }
private:
    std::string event_;
};

class RuleCondition {
public:
    void set_field(const std::string& v) { field_ = v; }
    void set_op(const std::string& v) { op_ = v; }
    void set_value(const std::string& v) { value_ = v; }
private:
    std::string field_;
    std::string op_;
    std::string value_;
};

class RuleAction {
public:
    void set_type(const std::string& v) { type_ = v; }
    void set_target(const std::string& v) { target_ = v; }
private:
    std::string type_;
    std::string target_;
};

class RuleDefinition {
public:
    void set_id(const std::string& v) { id_ = v; }
    void set_name(const std::string& v) { name_ = v; }
    void set_description(const std::string& v) { description_ = v; }
    
    RuleTrigger* mutable_trigger() { return &trigger_; }
    RuleCondition* add_conditions() { conditions_.emplace_back(); return &conditions_.back(); }
    RuleAction* add_actions() { actions_.emplace_back(); return &actions_.back(); }
    
    void set_priority(uint32_t v) { priority_ = v; }
    void set_enabled(bool v) { enabled_ = v; }
    void set_rollout_ratio(double v) { rollout_ratio_ = v; }
    
private:
    std::string id_;
    std::string name_;
    std::string description_;
    RuleTrigger trigger_;
    std::vector<RuleCondition> conditions_;
    std::vector<RuleAction> actions_;
    uint32_t priority_ = 0;
    bool enabled_ = true;
    double rollout_ratio_ = 1.0;
};

class BalanceConfig {
public:
    void set_max_score(uint32_t v) { max_score_ = v; }
    void set_elimination_per_round(uint32_t v) { elimination_per_round_ = v; }
    void set_revive_probability(double v) { revive_probability_ = v; }
    
private:
    uint32_t max_score_ = 0;
    uint32_t elimination_per_round_ = 0;
    double revive_probability_ = 0.0;
};

class EliminationRule {
public:
    void set_mode(const std::string& v) { mode_ = v; }
    const std::string& mode() const { return mode_; }
    void set_rule_version(const std::string& v) { rule_version_ = v; }
    void set_player_count(uint32_t v) { player_count_ = v; }
    void set_round_count(uint32_t v) { round_count_ = v; }
    void set_duration_seconds(uint32_t v) { duration_seconds_ = v; }
    
    RuleDefinition* add_rules() { rules_.emplace_back(); return &rules_.back(); }
    BalanceConfig* mutable_balance() { return &balance_; }
    
private:
    std::string mode_;
    std::string rule_version_;
    uint32_t player_count_ = 0;
    uint32_t round_count_ = 0;
    uint32_t duration_seconds_ = 0;
    std::vector<RuleDefinition> rules_;
    BalanceConfig balance_;
};

// ============================================================================
//  AssetAggregate（顶层 + oneof content）
// ============================================================================
class AssetAggregate {
public:
    // oneof 标签
    enum ContentCase {
        CONTENT_NOT_SET = 0,
        kExam = 100,
        kRule = 101,
    };
    
    ContentCase content_case() const { return content_case_; }
    
    Identity* mutable_identity() { return &identity_; }
    const Identity& identity() const { return identity_; }
    
    Governance* mutable_governance() { return &governance_; }
    const Governance& governance() const { return governance_; }
    
    Lifecycle* mutable_lifecycle() { return &lifecycle_; }
    const Lifecycle& lifecycle() const { return lifecycle_; }
    
    SecuritiesExam* mutable_exam() {
        content_case_ = kExam;
        if (!std::holds_alternative<SecuritiesExam>(content_)) {
            content_ = SecuritiesExam{};
        }
        return &std::get<SecuritiesExam>(content_);
    }
    const SecuritiesExam& exam() const { return std::get<SecuritiesExam>(content_); }
    
    EliminationRule* mutable_rule() {
        content_case_ = kRule;
        if (!std::holds_alternative<EliminationRule>(content_)) {
            content_ = EliminationRule{};
        }
        return &std::get<EliminationRule>(content_);
    }
    const EliminationRule& rule() const { return std::get<EliminationRule>(content_); }
    
private:
    Identity identity_;
    Governance governance_;
    Lifecycle lifecycle_;
    std::variant<std::monostate, SecuritiesExam, EliminationRule> content_;
    ContentCase content_case_ = CONTENT_NOT_SET;
};

}  // namespace hermes::asset::v3
