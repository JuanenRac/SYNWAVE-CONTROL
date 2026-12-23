// =============================================================================
// SYNWAVE - include/synwave/node_registry.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The nodes of the unit as the control computer keeps them: who announces itself, who has been enrolled and how each one is.
// No bus exists yet: the announcements come from a test or a simulator. The registry holds no FPGA link, supervisor or
// stage: enrolling a node cannot enable the RF. All it offers the rest is a reason to hold back (all_enrolled_online).
namespace synwave::control {

enum class NodeKind { PowerAmplifier, PowerSupply, FanBoard };

enum class NodeStatus {
    Discovered,  // announces itself and is not enrolled
    Online,      // enrolled and well
    Silent,      // enrolled and not heard
    Fault,       // says that something is wrong
    Replaced,    // another unit announces itself at that place
    Conflict     // two units at the same place
};

inline const char* node_status_name(NodeStatus status) {
    switch (status) {
        case NodeStatus::Discovered: return "discovered";
        case NodeStatus::Online: return "online";
        case NodeStatus::Silent: return "silent";
        case NodeStatus::Fault: return "fault";
        case NodeStatus::Replaced: return "replaced";
        case NodeStatus::Conflict: return "conflict";
    }
    return "?";
}

// `id` is the place in the unit; `fingerprint` tells one board from another.
struct NodeAnnouncement {
    std::string id;
    NodeKind kind = NodeKind::PowerAmplifier;
    std::string fingerprint;
    bool fault = false;
};

struct NodeInfo {
    std::string id;
    NodeKind kind = NodeKind::PowerAmplifier;
    std::string fingerprint;
    NodeStatus status = NodeStatus::Discovered;
    bool enrolled = false;
};

enum class EnrolResult { Enrolled, NotAuthorised, NotHeard, AlreadyEnrolled, AddressConflict, FingerprintMismatch, Full };

// A node the amplifier profile of the installation expects: its place and its kind.
struct ExpectedNode {
    std::string id;
    NodeKind kind = NodeKind::PowerAmplifier;
};

enum class ProfileProblem {
    Missing,      // expected and not heard
    NotEnrolled,  // expected and heard, but nobody enrolled it
    WrongKind,    // another kind of node at that place
    NotHealthy,   // enrolled, heard and not online: fault, replaced or conflict
    Unexpected    // heard or enrolled and not in the profile
};

struct ProfileFinding {
    std::string id;
    ProfileProblem problem = ProfileProblem::Missing;
};

class NodeRegistry {
public:
    static constexpr std::size_t kEnrolledMax = 64;
    static constexpr std::size_t kHeardMax = 128;
    static constexpr std::size_t kTextMax = 64;

    // A node not heard for more than `silent_after_ticks` ticks is silent; at least one.
    explicit NodeRegistry(int silent_after_ticks) : silent_after_(silent_after_ticks < 1 ? 1 : silent_after_ticks) {}

    void tick() {
        ++now_;
        for (auto entry = heard_.begin(); entry != heard_.end();) {
            entry = fresh(entry->second) ? std::next(entry) : heard_.erase(entry);
        }
    }

    // False when the announcement is empty, too long or there is no room for another unit.
    bool announce(const NodeAnnouncement& claim) {
        if (claim.id.empty() || claim.id.size() > kTextMax || claim.fingerprint.empty() || claim.fingerprint.size() > kTextMax) {
            return false;
        }
        const Key key{claim.id, claim.fingerprint};
        if (heard_.find(key) == heard_.end() && heard_.size() >= kHeardMax) {
            return false;
        }
        heard_[key] = Heard{claim, now_};
        return true;
    }

    // The caller says who authorised it and which unit it saw; another unit at that place is not enrolled.
    EnrolResult enrol(const std::string& id, std::string_view fingerprint, std::string_view authorised_by) {
        if (authorised_by.empty()) {
            return EnrolResult::NotAuthorised;
        }
        if (enrolled_.count(id) != 0) {
            return EnrolResult::AlreadyEnrolled;
        }
        const std::vector<const Heard*> units = answering(id);
        if (units.empty()) {
            return EnrolResult::NotHeard;
        }
        if (units.size() > 1) {
            return EnrolResult::AddressConflict;
        }
        const NodeAnnouncement& unit = units.front()->claim;
        if (unit.fingerprint != fingerprint) {
            return EnrolResult::FingerprintMismatch;
        }
        if (enrolled_.size() >= kEnrolledMax) {
            return EnrolResult::Full;
        }
        enrolled_[id] = Enrolled{unit.kind, unit.fingerprint};
        return EnrolResult::Enrolled;
    }

    bool remove(const std::string& id, std::string_view authorised_by) {
        return !authorised_by.empty() && enrolled_.erase(id) != 0;
    }

    // Enrolled nodes first, then the ones only announcing themselves; each list by place.
    std::vector<NodeInfo> nodes() const {
        std::vector<NodeInfo> list;
        for (const auto& [id, node] : enrolled_) {
            list.push_back(NodeInfo{id, node.kind, node.fingerprint, status_of(id, node), true});
        }
        std::set<std::string> others;
        for (const auto& [key, unit] : heard_) {
            if (enrolled_.count(key.first) == 0 && fresh(unit)) {
                others.insert(key.first);
            }
        }
        for (const std::string& id : others) {
            const std::vector<const Heard*> units = answering(id);
            const NodeAnnouncement& unit = units.front()->claim;
            const NodeStatus status = units.size() > 1 ? NodeStatus::Conflict : NodeStatus::Discovered;
            list.push_back(NodeInfo{id, unit.kind, unit.fingerprint, status, false});
        }
        return list;
    }

    // False with no node enrolled, or when an enrolled one is not online, or a place is disputed, or an unknown node
    // announces itself. It can only be a reason not to arm; true grants nothing.
    bool all_enrolled_online() const {
        const std::vector<NodeInfo> list = nodes();
        if (list.empty()) {
            return false;
        }
        for (const NodeInfo& node : list) {
            if (!node.enrolled || node.status != NodeStatus::Online) {
                return false;
            }
        }
        return true;
    }

    // What differs between the nodes and the profile: expected places first, in the order given (the first entry of a
    // place counts), then the unexpected ones. Empty means they agree. It can only be a reason not to arm; empty grants
    // nothing.
    std::vector<ProfileFinding> compare_with(const std::vector<ExpectedNode>& expected) const {
        const std::vector<NodeInfo> list = nodes();
        std::vector<ProfileFinding> findings;
        std::set<std::string> wanted;
        for (const ExpectedNode& want : expected) {
            if (!wanted.insert(want.id).second) {
                continue;
            }
            const auto node = std::find_if(list.begin(), list.end(), [&want](const NodeInfo& info) { return info.id == want.id; });
            if (node == list.end() || node->status == NodeStatus::Silent) {
                findings.push_back(ProfileFinding{want.id, ProfileProblem::Missing});
            } else if (node->kind != want.kind) {
                findings.push_back(ProfileFinding{want.id, ProfileProblem::WrongKind});
            } else if (!node->enrolled) {
                findings.push_back(ProfileFinding{want.id, ProfileProblem::NotEnrolled});
            } else if (node->status != NodeStatus::Online) {
                findings.push_back(ProfileFinding{want.id, ProfileProblem::NotHealthy});
            }
        }
        for (const NodeInfo& node : list) {
            if (wanted.count(node.id) == 0) {
                findings.push_back(ProfileFinding{node.id, ProfileProblem::Unexpected});
            }
        }
        return findings;
    }

private:
    using Key = std::pair<std::string, std::string>;
    struct Heard {
        NodeAnnouncement claim;
        std::uint64_t at = 0;
    };
    struct Enrolled {
        NodeKind kind = NodeKind::PowerAmplifier;
        std::string fingerprint;
    };

    bool fresh(const Heard& unit) const { return now_ - unit.at <= static_cast<std::uint64_t>(silent_after_); }

    std::vector<const Heard*> answering(const std::string& id) const {
        std::vector<const Heard*> units;
        for (auto entry = heard_.lower_bound(Key{id, std::string()}); entry != heard_.end() && entry->first.first == id; ++entry) {
            if (fresh(entry->second)) {
                units.push_back(&entry->second);
            }
        }
        return units;
    }

    NodeStatus status_of(const std::string& id, const Enrolled& node) const {
        const std::vector<const Heard*> units = answering(id);
        if (units.empty()) {
            return NodeStatus::Silent;
        }
        if (units.size() > 1) {
            return NodeStatus::Conflict;
        }
        const NodeAnnouncement& unit = units.front()->claim;
        if (unit.fingerprint != node.fingerprint || unit.kind != node.kind) {
            return NodeStatus::Replaced;
        }
        return unit.fault ? NodeStatus::Fault : NodeStatus::Online;
    }

    int silent_after_;
    std::uint64_t now_ = 0;
    std::map<Key, Heard> heard_;
    std::map<std::string, Enrolled> enrolled_;
};

}  // namespace synwave::control
