// =============================================================================
// SYNWAVE - tests/test_node_registry.cpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// Discovery, enrolment, health and removal of the nodes, with announcements made up by the test.
#include "synwave/node_registry.hpp"

#include <string>
#include <utility>

#include "test_support.hpp"

using namespace synwave::control;

namespace {

const NodeAnnouncement kAmplifier{"pa-1", NodeKind::PowerAmplifier, "a1a1a1a1", false};
const NodeAnnouncement kOther{"pa-1", NodeKind::PowerAmplifier, "b2b2b2b2", false};
const NodeAnnouncement kSupply{"supply-1", NodeKind::PowerSupply, "c3c3c3c3", false};

NodeStatus status_of(const NodeRegistry& registry, const std::string& id) {
    for (const NodeInfo& node : registry.nodes()) {
        if (node.id == id) {
            return node.status;
        }
    }
    return NodeStatus::Silent;
}

bool a_node_that_announces_itself_is_discovered_and_not_enrolled() {
    NodeRegistry registry(3);
    CHECK(registry.nodes().empty());
    CHECK(registry.announce(kAmplifier));
    CHECK(registry.nodes().size() == 1);
    CHECK(!registry.nodes()[0].enrolled);
    CHECK(status_of(registry, "pa-1") == NodeStatus::Discovered);
    CHECK(!registry.announce(NodeAnnouncement{"", NodeKind::FanBoard, "a1", false}));
    CHECK(!registry.announce(NodeAnnouncement{"fans-1", NodeKind::FanBoard, "", false}));
    return true;
}

bool enrolment_needs_an_authorisation_and_the_unit_seen() {
    NodeRegistry registry(3);
    CHECK(registry.enrol("pa-1", "a1a1a1a1", "admin") == EnrolResult::NotHeard);
    registry.announce(kAmplifier);
    CHECK(registry.enrol("pa-1", "a1a1a1a1", "") == EnrolResult::NotAuthorised);
    CHECK(registry.enrol("pa-1", "b2b2b2b2", "admin") == EnrolResult::FingerprintMismatch);
    CHECK(registry.enrol("pa-1", "a1a1a1a1", "admin") == EnrolResult::Enrolled);
    CHECK(registry.enrol("pa-1", "a1a1a1a1", "admin") == EnrolResult::AlreadyEnrolled);
    CHECK(status_of(registry, "pa-1") == NodeStatus::Online);
    return true;
}

bool health_follows_what_is_heard() {
    NodeRegistry registry(3);
    registry.announce(kAmplifier);
    CHECK(registry.enrol("pa-1", "a1a1a1a1", "admin") == EnrolResult::Enrolled);
    for (int i = 0; i < 3; ++i) {
        registry.tick();
    }
    CHECK(status_of(registry, "pa-1") == NodeStatus::Online);
    registry.tick();
    CHECK(status_of(registry, "pa-1") == NodeStatus::Silent);

    NodeAnnouncement failing = kAmplifier;
    failing.fault = true;
    registry.announce(failing);
    CHECK(status_of(registry, "pa-1") == NodeStatus::Fault);
    registry.announce(kOther);
    CHECK(status_of(registry, "pa-1") == NodeStatus::Conflict);
    for (int i = 0; i < 4; ++i) {
        registry.tick();
    }
    registry.announce(kOther);
    CHECK(status_of(registry, "pa-1") == NodeStatus::Replaced);
    return true;
}

bool two_units_at_one_place_are_not_enrolled() {
    NodeRegistry registry(3);
    registry.announce(kAmplifier);
    registry.announce(kOther);
    CHECK(status_of(registry, "pa-1") == NodeStatus::Conflict);
    CHECK(registry.enrol("pa-1", "a1a1a1a1", "admin") == EnrolResult::AddressConflict);
    return true;
}

bool removal_needs_an_authorisation_and_the_node_is_discovered_again() {
    NodeRegistry registry(3);
    registry.announce(kAmplifier);
    registry.enrol("pa-1", "a1a1a1a1", "admin");
    CHECK(!registry.remove("pa-1", ""));
    CHECK(!registry.remove("pa-2", "admin"));
    CHECK(registry.remove("pa-1", "admin"));
    CHECK(status_of(registry, "pa-1") == NodeStatus::Discovered);
    return true;
}

bool only_a_full_and_healthy_set_stops_being_a_reason_to_hold_back() {
    NodeRegistry registry(3);
    CHECK(!registry.all_enrolled_online());
    registry.announce(kAmplifier);
    CHECK(!registry.all_enrolled_online());
    registry.enrol("pa-1", "a1a1a1a1", "admin");
    CHECK(registry.all_enrolled_online());
    registry.announce(kSupply);
    CHECK(!registry.all_enrolled_online());
    registry.enrol("supply-1", "c3c3c3c3", "admin");
    CHECK(registry.all_enrolled_online());
    for (int i = 0; i < 4; ++i) {
        registry.tick();
    }
    CHECK(!registry.all_enrolled_online());
    return true;
}

bool the_lists_are_bounded() {
    NodeRegistry registry(3);
    for (std::size_t i = 0; i < NodeRegistry::kHeardMax; ++i) {
        CHECK(registry.announce(NodeAnnouncement{"n" + std::to_string(i), NodeKind::FanBoard, "f0", false}));
    }
    CHECK(!registry.announce(NodeAnnouncement{"one-more", NodeKind::FanBoard, "f0", false}));
    for (std::size_t i = 0; i < NodeRegistry::kEnrolledMax; ++i) {
        CHECK(registry.enrol("n" + std::to_string(i), "f0", "admin") == EnrolResult::Enrolled);
    }
    CHECK(registry.enrol("n100", "f0", "admin") == EnrolResult::Full);
    return true;
}

bool has(const std::vector<ProfileFinding>& findings, const std::string& id, ProfileProblem problem) {
    for (const ProfileFinding& finding : findings) {
        if (finding.id == id && finding.problem == problem) {
            return true;
        }
    }
    return false;
}

bool the_nodes_are_compared_with_the_profile() {
    NodeRegistry registry(3);
    CHECK(registry.compare_with({}).empty());
    const std::vector<ExpectedNode> profile{{"pa-1", NodeKind::PowerAmplifier}, {"supply-1", NodeKind::PowerSupply}};
    CHECK(registry.compare_with(profile).size() == 2);
    CHECK(has(registry.compare_with(profile), "pa-1", ProfileProblem::Missing));

    registry.announce(kAmplifier);
    registry.announce(kSupply);
    CHECK(has(registry.compare_with(profile), "pa-1", ProfileProblem::NotEnrolled));
    registry.enrol("pa-1", "a1a1a1a1", "admin");
    registry.enrol("supply-1", "c3c3c3c3", "admin");
    CHECK(registry.compare_with(profile).empty());
    CHECK(registry.compare_with({{"pa-1", NodeKind::PowerAmplifier}, {"pa-1", NodeKind::FanBoard}, {"supply-1", NodeKind::PowerSupply}}).empty());

    CHECK(has(registry.compare_with({{"pa-1", NodeKind::FanBoard}}), "pa-1", ProfileProblem::WrongKind));
    CHECK(has(registry.compare_with({{"pa-1", NodeKind::FanBoard}}), "supply-1", ProfileProblem::Unexpected));

    NodeAnnouncement failing = kAmplifier;
    failing.fault = true;
    registry.announce(failing);
    CHECK(has(registry.compare_with(profile), "pa-1", ProfileProblem::NotHealthy));
    registry.announce(NodeAnnouncement{"fans-1", NodeKind::FanBoard, "d4d4d4d4", false});
    CHECK(has(registry.compare_with(profile), "fans-1", ProfileProblem::Unexpected));

    for (int i = 0; i < 4; ++i) {
        registry.tick();
    }
    CHECK(has(registry.compare_with(profile), "pa-1", ProfileProblem::Missing));
    CHECK(has(registry.compare_with(profile), "supply-1", ProfileProblem::Missing));
    return true;
}

}  // namespace

int main() {
    return run_cases({
        {"a_node_that_announces_itself_is_discovered_and_not_enrolled", a_node_that_announces_itself_is_discovered_and_not_enrolled},
        {"enrolment_needs_an_authorisation_and_the_unit_seen", enrolment_needs_an_authorisation_and_the_unit_seen},
        {"health_follows_what_is_heard", health_follows_what_is_heard},
        {"two_units_at_one_place_are_not_enrolled", two_units_at_one_place_are_not_enrolled},
        {"removal_needs_an_authorisation_and_the_node_is_discovered_again", removal_needs_an_authorisation_and_the_node_is_discovered_again},
        {"only_a_full_and_healthy_set_stops_being_a_reason_to_hold_back", only_a_full_and_healthy_set_stops_being_a_reason_to_hold_back},
        {"the_lists_are_bounded", the_lists_are_bounded},
        {"the_nodes_are_compared_with_the_profile", the_nodes_are_compared_with_the_profile},
    }) == 0
               ? 0
               : 1;
}
