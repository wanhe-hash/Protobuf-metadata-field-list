#include "state_machine.h"
#include "asset_meta.pb.h"
#include <iostream>

using namespace hermes;

// 关键修复 #1: 把 asset_meta.pb.h 的类型也引进来
// (state_machine.h 内部已经做了 using, 这里 main.cpp 也加一份更稳)
using hermes::asset::v3::AssetAggregate;
using hermes::asset::v3::AssetState;
using hermes::asset::v3::AssetType;
using hermes::asset::v3::SecuritiesExam;
using hermes::asset::v3::Transition;
using hermes::asset::v3::TransitionContext;

int main() {
    // ============ 初始化 ============
    EventStore store("events.db");
    StateMachine sm;
    sm.SetPermissionChecker(MakeDefaultPermissionChecker());
    sm.SetBusinessRuleChecker(MakeDefaultBusinessRuleChecker());

    // ============ Step 1: Alice 创建草稿 ============
    AssetAggregate asset;
    asset.mutable_identity()->set_asset_id("01HXYZABC...");
    asset.mutable_identity()->set_asset_type(AssetType::SECURITIES_EXAM);
    asset.mutable_identity()->set_tenant_id("t_001");
    asset.mutable_governance()->set_owner_id("user:u_alice");
    asset.mutable_governance()->add_roles("exam_editor");
    asset.mutable_lifecycle()->set_current_state(AssetState::DRAFT);
    asset.mutable_lifecycle()->set_current_version_id("1.0.0");

    auto* exam = asset.mutable_exam();
    exam->set_category("证券从业");
    exam->set_year(2024);
    exam->set_difficulty(2);
    exam->set_stem("下列关于证券发行的说法正确的是？");
    exam->add_options()->set_key("A");
    exam->add_options()->set_key("B");
    exam->add_options()->set_key("C");
    exam->add_options()->set_key("D");
    exam->set_answer("C");

    Subject alice{"user:u_alice", "user", {"exam_editor"}, "t_001", false};
    Subject bob{"user:u_bob", "user", {"exam_editor", "reviewer"}, "t_001", false};

    // ============ Step 2: Alice 提交审核 ============
    try {
        TransitionContext ctx;
        sm.Apply(asset, Transition::SUBMIT, alice, "Q3 新题", ctx, store);
        std::cout << "Submit OK, now state: "
                  << StateMachine::StateName(asset.lifecycle().current_state())
                  << "\n";
    } catch (const StateTransitionError& e) {
        std::cerr << "Transition error: " << e.what() << "\n";
        return 1;
    } catch (const PermissionDenied& e) {
        std::cerr << "Permission denied: " << e.what() << "\n";
        return 1;
    }

    // ============ Step 3: Bob 审核通过 ============
    // 关键修复: Bob != asset.governance().owner_id (Alice), 通过职责分离校验
    try {
        sm.Apply(asset, Transition::APPROVE, bob, "题干严谨", {}, store);
        std::cout << "Approve OK\n";
    } catch (const PermissionDenied& e) {
        std::cerr << "Bob 失败: " << e.what() << "\n";
    }

    // ============ Step 4: Bob 发布 ============
    try {
        sm.Apply(asset, Transition::PUBLISH, bob, "正式发布", {}, store);
        std::cout << "Publish OK, final state: "
                  << StateMachine::StateName(asset.lifecycle().current_state())
                  << "\n";
    } catch (const BusinessRuleViolation& e) {
        std::cerr << "业务规则: " << e.what() << "\n";
    }

    // ============ 验证: Replay ============
    AssetState replayed = sm.Replay(asset.identity().asset_id(), store);
    std::cout << "Replayed state: " << StateMachine::StateName(replayed) << "\n";

    // ============ 非法转换: 试图再次 PUBLISH ============
    try {
        sm.Apply(asset, Transition::PUBLISH, bob, "再发一次", {}, store);
    } catch (const StateTransitionError& e) {
        std::cout << "预期失败: " << e.what() << "\n";
    }

    return 0;
}
