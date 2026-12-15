#include "teamwork.hpp"

#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <utility>

namespace kiln {
namespace {

using nlohmann::json;

TeamworkResult fail(const std::string& m) {
    TeamworkResult r;
    r.ok = false;
    r.message = m;
    return r;
}
TeamworkResult ok(json data, const std::string& m = "") {
    TeamworkResult r;
    r.ok = true;
    r.message = m;
    r.data = std::move(data);
    return r;
}
double num(const json& op, const char* k, double d) {
    return op.contains(k) && op[k].is_number() ? op[k].get<double>() : d;
}
std::string str(const json& op, const char* k, const std::string& d = "") {
    return op.contains(k) && op[k].is_string() ? op[k].get<std::string>() : d;
}
double clampd(double v, double lo, double hi) {
    return std::max(lo, std::min(hi, v));
}
std::vector<std::string> str_list(const json& op, const char* k) {
    std::vector<std::string> out;
    if (op.contains(k) && op[k].is_array())
        for (const auto& v : op[k])
            if (v.is_string()) out.push_back(v.get<std::string>());
    return out;
}
json str_array(const std::vector<std::string>& v) {
    json a = json::array();
    for (const auto& s : v) a.push_back(s);
    return a;
}

CrewTask* find_task(Scene& s, const std::string& name) {
    for (auto& t : s.teamwork.tasks)
        if (t.name == name) return &t;
    return nullptr;
}
const CrewTask* find_task_c(const Scene& s, const std::string& name) {
    for (const auto& t : s.teamwork.tasks)
        if (t.name == name) return &t;
    return nullptr;
}
std::string task_name_of(const json& op) {
    std::string n = str(op, "task");
    if (n.empty()) n = str(op, "name");
    if (n.empty()) n = str(op, "target");
    return n;
}
CrewTask* need_task(Scene& s, const json& op, std::string& err) {
    std::string n = task_name_of(op);
    if (n.empty()) {
        if (s.teamwork.tasks.size() == 1) return &s.teamwork.tasks.front();
        err = "name the crew task (task=...)";
        return nullptr;
    }
    CrewTask* t = find_task(s, n);
    if (!t) err = "unknown crew task '" + n + "'";
    return t;
}
bool active_status(const std::string& st) {
    return st == "claimed" || st == "in_progress" || st == "blocked";
}
bool lease_expired(const TeamworkState& tw, const CrewTask& t) {
    return active_status(t.status) && t.claimed_tick >= 0 &&
           tw.tick - t.claimed_tick > t.lease_ticks;
}
std::vector<std::string> scope_overlap(const CrewTask& a, const CrewTask& b) {
    std::set<std::string> bs(b.scope.begin(), b.scope.end());
    std::vector<std::string> out;
    for (const auto& o : a.scope)
        if (bs.count(o)) out.push_back(o);
    return out;
}
bool deps_done(const Scene& s, const CrewTask& t,
               std::vector<std::string>* pending = nullptr) {
    bool all = true;
    for (const auto& d : t.depends_on) {
        const CrewTask* dt = find_task_c(s, d);
        if (!dt || dt->status != "done") {
            all = false;
            if (pending) pending->push_back(d);
        }
    }
    return all;
}
// Cycle detection over depends_on (DFS colouring). Returns the
// task names found on a cycle, empty when acyclic.
std::vector<std::string> cycle_members(const Scene& s) {
    std::map<std::string, int> colour;  // 0 white 1 grey 2 black
    std::vector<std::string> stack, cyc;
    std::function<void(const std::string&)> dfs = [&](const std::string& n) {
        colour[n] = 1;
        stack.push_back(n);
        const CrewTask* t = find_task_c(s, n);
        if (t) {
            for (const auto& d : t->depends_on) {
                if (!find_task_c(s, d)) continue;
                if (colour[d] == 1) {
                    auto it = std::find(stack.begin(), stack.end(), d);
                    for (auto i = it; i != stack.end(); ++i)
                        if (std::find(cyc.begin(), cyc.end(), *i) == cyc.end())
                            cyc.push_back(*i);
                } else if (colour[d] == 0) {
                    dfs(d);
                }
            }
        }
        stack.pop_back();
        colour[n] = 2;
    };
    for (const auto& t : s.teamwork.tasks)
        if (colour[t.name] == 0) dfs(t.name);
    return cyc;
}
// Critical path: longest effort-weighted dependency chain.
double critical_path(const Scene& s, std::vector<std::string>* chain) {
    std::map<std::string, double> memo;
    std::map<std::string, std::vector<std::string>> chains;
    std::set<std::string> visiting;
    std::function<double(const std::string&)> solve =
        [&](const std::string& n) -> double {
        auto it = memo.find(n);
        if (it != memo.end()) return it->second;
        const CrewTask* t = find_task_c(s, n);
        if (!t || visiting.count(n)) return 0;
        visiting.insert(n);
        double best = 0;
        std::vector<std::string> best_chain;
        for (const auto& d : t->depends_on) {
            double v = solve(d);
            if (v > best) { best = v; best_chain = chains[d]; }
        }
        visiting.erase(n);
        memo[n] = best + t->effort;
        best_chain.push_back(n);
        chains[n] = best_chain;
        return memo[n];
    };
    double best = 0;
    std::string best_name;
    for (const auto& t : s.teamwork.tasks) {
        double v = solve(t.name);
        if (v > best) { best = v; best_name = t.name; }
    }
    if (chain && !best_name.empty()) *chain = chains[best_name];
    return best;
}
json task_json(const TeamworkState& tw, const CrewTask& t) {
    return {{"name", t.name}, {"title", t.title},
            {"created_by", t.created_by}, {"owner", t.owner},
            {"reviewer", t.reviewer}, {"status", t.status},
            {"scope", str_array(t.scope)},
            {"depends_on", str_array(t.depends_on)},
            {"priority", t.priority}, {"effort", t.effort},
            {"progress", t.progress}, {"evidence", t.evidence},
            {"block_reason", t.block_reason},
            {"claimed_tick", t.claimed_tick},
            {"lease_ticks", t.lease_ticks},
            {"lease_expired", lease_expired(tw, t)},
            {"updated_tick", t.updated_tick}};
}
struct Issue { std::string kind, task, detail; };
std::vector<Issue> audit_issues(const Scene& s) {
    std::vector<Issue> out;
    const TeamworkState& tw = s.teamwork;
    for (const auto& n : cycle_members(s))
        out.push_back({"dependency_cycle", n, "task is on a dependency cycle"});
    for (const auto& t : tw.tasks) {
        for (const auto& d : t.depends_on)
            if (!find_task_c(s, d))
                out.push_back({"unknown_dependency", t.name,
                               "depends on unknown task '" + d + "'"});
        if (lease_expired(tw, t))
            out.push_back({"lease_expired", t.name,
                           "owner '" + t.owner + "' lease expired at tick " +
                           std::to_string(t.claimed_tick + t.lease_ticks)});
        if (t.status == "done" && t.evidence.empty())
            out.push_back({"done_without_evidence", t.name,
                           "completed with no evidence text"});
        if (t.status == "done") {
            bool approved = false;
            for (const auto& r : tw.reviews)
                if (r.task == t.name && r.verdict == "approve") approved = true;
            if (!approved)
                out.push_back({"done_without_approval", t.name,
                               "no approving review verdict"});
        }
        if (active_status(t.status) && t.owner.empty())
            out.push_back({"active_without_owner", t.name,
                           "status " + t.status + " with no owner"});
        if (t.status == "blocked" && deps_done(s, t) &&
            t.block_reason.empty())
            out.push_back({"blocked_without_reason", t.name,
                           "blocked, dependencies done, no reason stated"});
    }
    for (size_t i = 0; i < tw.tasks.size(); ++i)
        for (size_t j = i + 1; j < tw.tasks.size(); ++j) {
            const CrewTask& a = tw.tasks[i];
            const CrewTask& b = tw.tasks[j];
            if (!active_status(a.status) || !active_status(b.status)) continue;
            if (a.owner.empty() || a.owner == b.owner) continue;
            auto ov = scope_overlap(a, b);
            if (!ov.empty())
                out.push_back({"scope_conflict", a.name,
                               "shares scope with '" + b.name + "' (" +
                               ov.front() + ") under different owners"});
        }
    for (const auto& h : tw.handoffs)
        if (h.status == "offered" && tw.tick - h.tick > 50)
            out.push_back({"stale_handoff", h.task,
                           "handoff '" + h.name + "' offered at tick " +
                           std::to_string(h.tick) + ", never accepted"});
    return out;
}
json issues_json(const std::vector<Issue>& v) {
    json a = json::array();
    for (const auto& i : v)
        a.push_back({{"kind", i.kind}, {"task", i.task}, {"detail", i.detail}});
    return a;
}
double gate_score(const Scene& s, const std::vector<Issue>& issues) {
    if (s.teamwork.tasks.empty()) return 1.0;
    double penalty = 0;
    for (const auto& i : issues)
        penalty += (i.kind == "dependency_cycle" ||
                    i.kind == "scope_conflict") ? 0.25 : 0.1;
    return clampd(1.0 - penalty, 0, 1);
}

}  // namespace

json teamwork_to_json(const TeamworkState& st) {
    json j;
    j["tick"] = st.tick;
    j["tasks"] = json::array();
    for (const auto& t : st.tasks) j["tasks"].push_back(task_json(st, t));
    j["reviews"] = json::array();
    for (const auto& r : st.reviews)
        j["reviews"].push_back({{"task", r.task}, {"reviewer", r.reviewer},
                                {"verdict", r.verdict}, {"score", r.score},
                                {"notes", r.notes}, {"tick", r.tick}});
    j["handoffs"] = json::array();
    for (const auto& h : st.handoffs)
        j["handoffs"].push_back({{"name", h.name}, {"from", h.from_agent},
                                 {"to", h.to_agent}, {"task", h.task},
                                 {"summary", h.summary},
                                 {"artifacts", str_array(h.artifacts)},
                                 {"status", h.status}, {"tick", h.tick}});
    j["votes"] = json::array();
    for (const auto& v : st.votes)
        j["votes"].push_back({{"topic", v.topic}, {"voter", v.voter},
                              {"choice", v.choice}, {"weight", v.weight},
                              {"tick", v.tick}});
    return j;
}
void teamwork_from_json(const json& j, TeamworkState& st) {
    st = TeamworkState{};
    st.tick = j.value("tick", 0L);
    if (j.contains("tasks") && j["tasks"].is_array())
        for (const auto& jt : j["tasks"]) {
            CrewTask t;
            t.name = jt.value("name", "");
            t.title = jt.value("title", "");
            t.created_by = jt.value("created_by", "");
            t.owner = jt.value("owner", "");
            t.reviewer = jt.value("reviewer", "");
            t.status = jt.value("status", "open");
            t.scope = str_list(jt, "scope");
            t.depends_on = str_list(jt, "depends_on");
            t.priority = jt.value("priority", 3);
            t.effort = jt.value("effort", 1.0);
            t.progress = jt.value("progress", 0.0);
            t.evidence = jt.value("evidence", "");
            t.block_reason = jt.value("block_reason", "");
            t.claimed_tick = jt.value("claimed_tick", -1L);
            t.lease_ticks = jt.value("lease_ticks", 50L);
            t.updated_tick = jt.value("updated_tick", 0L);
            st.tasks.push_back(t);
        }
    if (j.contains("reviews") && j["reviews"].is_array())
        for (const auto& jr : j["reviews"]) {
            CrewReview r;
            r.task = jr.value("task", "");
            r.reviewer = jr.value("reviewer", "");
            r.verdict = jr.value("verdict", "");
            r.score = jr.value("score", 0.0);
            r.notes = jr.value("notes", "");
            r.tick = jr.value("tick", 0L);
            st.reviews.push_back(r);
        }
    if (j.contains("handoffs") && j["handoffs"].is_array())
        for (const auto& jh : j["handoffs"]) {
            CrewHandoff h;
            h.name = jh.value("name", "");
            h.from_agent = jh.value("from", "");
            h.to_agent = jh.value("to", "");
            h.task = jh.value("task", "");
            h.summary = jh.value("summary", "");
            h.artifacts = str_list(jh, "artifacts");
            h.status = jh.value("status", "offered");
            h.tick = jh.value("tick", 0L);
            st.handoffs.push_back(h);
        }
    if (j.contains("votes") && j["votes"].is_array())
        for (const auto& jv : j["votes"]) {
            CrewVote v;
            v.topic = jv.value("topic", "");
            v.voter = jv.value("voter", "");
            v.choice = jv.value("choice", "");
            v.weight = jv.value("weight", 1.0);
            v.tick = jv.value("tick", 0L);
            st.votes.push_back(v);
        }
}

// --- read-only ---------------------------------------------------------------

TeamworkResult crew_task_list_op(Scene& s, const json& op) {
    (void)op;
    json names = json::array();
    for (const auto& t : s.teamwork.tasks) names.push_back(t.name);
    return ok({{"tasks", names}, {"count", s.teamwork.tasks.size()},
               {"tick", s.teamwork.tick}});
}
TeamworkResult crew_task_inspect_op(Scene& s, const json& op) {
    std::string err;
    CrewTask* t = need_task(s, op, err);
    if (!t) return fail(err);
    json d = task_json(s.teamwork, *t);
    std::vector<std::string> pending;
    d["deps_done"] = deps_done(s, *t, &pending);
    d["pending_deps"] = str_array(pending);
    return ok(d);
}
TeamworkResult crew_plan_report_op(Scene& s, const json& op) {
    (void)op;
    std::map<std::string, int> by_status;
    double effort_total = 0, effort_done = 0, weighted = 0;
    std::set<std::string> agents;
    for (const auto& t : s.teamwork.tasks) {
        by_status[t.status]++;
        if (t.status != "cancelled") {
            effort_total += t.effort;
            weighted += t.effort * (t.status == "done" ? 1.0 : t.progress);
            if (t.status == "done") effort_done += t.effort;
        }
        if (!t.owner.empty()) agents.insert(t.owner);
        if (!t.created_by.empty()) agents.insert(t.created_by);
    }
    json bs = json::object();
    for (const auto& kv : by_status) bs[kv.first] = kv.second;
    return ok({{"tasks", s.teamwork.tasks.size()}, {"by_status", bs},
               {"effort_total", effort_total}, {"effort_done", effort_done},
               {"completion", effort_total > 0 ? weighted / effort_total : 1.0},
               {"agents", agents.size()}, {"tick", s.teamwork.tick}});
}
TeamworkResult crew_dependency_report_op(Scene& s, const json& op) {
    (void)op;
    auto cyc = cycle_members(s);
    std::vector<std::string> chain;
    double cp = critical_path(s, &chain);
    json unknown = json::array();
    int edges = 0;
    for (const auto& t : s.teamwork.tasks)
        for (const auto& d : t.depends_on) {
            ++edges;
            if (!find_task_c(s, d))
                unknown.push_back({{"task", t.name}, {"missing", d}});
        }
    return ok({{"acyclic", cyc.empty()}, {"cycle_members", str_array(cyc)},
               {"edges", edges}, {"unknown_dependencies", unknown},
               {"critical_path_effort", cp},
               {"critical_path", str_array(chain)}});
}
TeamworkResult crew_claim_conflict_report_op(Scene& s, const json& op) {
    (void)op;
    json conflicts = json::array();
    const auto& tasks = s.teamwork.tasks;
    for (size_t i = 0; i < tasks.size(); ++i)
        for (size_t j = i + 1; j < tasks.size(); ++j) {
            const CrewTask& a = tasks[i];
            const CrewTask& b = tasks[j];
            if (!active_status(a.status) || !active_status(b.status)) continue;
            if (a.owner.empty() || a.owner == b.owner) continue;
            auto ov = scope_overlap(a, b);
            if (!ov.empty())
                conflicts.push_back({{"a", a.name}, {"b", b.name},
                                     {"owner_a", a.owner}, {"owner_b", b.owner},
                                     {"shared_scope", str_array(ov)}});
        }
    return ok({{"conflicts", conflicts},
               {"conflict_count", conflicts.size()},
               {"clean", conflicts.empty()}});
}
TeamworkResult crew_lease_report_op(Scene& s, const json& op) {
    (void)op;
    json rows = json::array();
    int expired = 0;
    for (const auto& t : s.teamwork.tasks) {
        if (!active_status(t.status)) continue;
        bool ex = lease_expired(s.teamwork, t);
        if (ex) ++expired;
        rows.push_back({{"task", t.name}, {"owner", t.owner},
                        {"claimed_tick", t.claimed_tick},
                        {"lease_ticks", t.lease_ticks},
                        {"age", s.teamwork.tick - t.claimed_tick},
                        {"expired", ex}});
    }
    return ok({{"leases", rows}, {"expired_count", expired},
               {"tick", s.teamwork.tick}});
}
TeamworkResult crew_workload_report_op(Scene& s, const json& op) {
    (void)op;
    std::map<std::string, json> per;
    for (const auto& t : s.teamwork.tasks) {
        if (t.owner.empty() || t.status == "cancelled") continue;
        json& a = per[t.owner];
        if (a.is_null())
            a = {{"agent", t.owner}, {"tasks", 0}, {"active", 0},
                 {"done", 0}, {"effort_open", 0.0}, {"effort_done", 0.0}};
        a["tasks"] = a["tasks"].get<int>() + 1;
        if (active_status(t.status)) a["active"] = a["active"].get<int>() + 1;
        if (t.status == "done") {
            a["done"] = a["done"].get<int>() + 1;
            a["effort_done"] = a["effort_done"].get<double>() + t.effort;
        } else {
            a["effort_open"] = a["effort_open"].get<double>() +
                               t.effort * (1.0 - t.progress);
        }
    }
    json rows = json::array();
    double mx = 0, mn = -1;
    for (const auto& kv : per) {
        rows.push_back(kv.second);
        double e = kv.second["effort_open"].get<double>();
        mx = std::max(mx, e);
        mn = mn < 0 ? e : std::min(mn, e);
    }
    return ok({{"agents", rows}, {"agent_count", rows.size()},
               {"effort_spread", rows.empty() ? 0.0 : mx - mn}});
}
TeamworkResult crew_review_report_op(Scene& s, const json& op) {
    std::string name = task_name_of(op);
    json rows = json::array();
    std::map<std::string, int> by_verdict;
    double score_sum = 0;
    for (const auto& r : s.teamwork.reviews) {
        if (!name.empty() && r.task != name) continue;
        by_verdict[r.verdict]++;
        score_sum += r.score;
        rows.push_back({{"task", r.task}, {"reviewer", r.reviewer},
                        {"verdict", r.verdict}, {"score", r.score},
                        {"notes", r.notes}, {"tick", r.tick}});
    }
    json bv = json::object();
    for (const auto& kv : by_verdict) bv[kv.first] = kv.second;
    return ok({{"reviews", rows}, {"count", rows.size()},
               {"by_verdict", bv},
               {"mean_score", rows.empty() ? 0.0
                                           : score_sum / rows.size()}});
}
TeamworkResult crew_consensus_report_op(Scene& s, const json& op) {
    std::string topic = str(op, "topic");
    // Latest vote per (topic, voter) counts.
    std::map<std::pair<std::string, std::string>, CrewVote> latest;
    for (const auto& v : s.teamwork.votes) latest[{v.topic, v.voter}] = v;
    std::map<std::string, std::map<std::string, double>> tally;
    std::map<std::string, int> voters;
    for (const auto& kv : latest) {
        tally[kv.second.topic][kv.second.choice] += kv.second.weight;
        voters[kv.second.topic]++;
    }
    json topics = json::array();
    for (const auto& tk : tally) {
        if (!topic.empty() && tk.first != topic) continue;
        double total = 0;
        std::string winner;
        double best = -1;
        json choices = json::object();
        for (const auto& ck : tk.second) {
            total += ck.second;
            choices[ck.first] = ck.second;
            if (ck.second > best) { best = ck.second; winner = ck.first; }
        }
        double share = total > 0 ? best / total : 0;
        topics.push_back({{"topic", tk.first}, {"choices", choices},
                          {"voters", voters[tk.first]},
                          {"winner", winner}, {"winner_share", share},
                          {"consensus", share >= 2.0 / 3.0}});
    }
    return ok({{"topics", topics}, {"topic_count", topics.size()}});
}
TeamworkResult crew_handoff_report_op(Scene& s, const json& op) {
    (void)op;
    json rows = json::array();
    std::map<std::string, int> by_status;
    for (const auto& h : s.teamwork.handoffs) {
        by_status[h.status]++;
        rows.push_back({{"name", h.name}, {"from", h.from_agent},
                        {"to", h.to_agent}, {"task", h.task},
                        {"summary", h.summary},
                        {"artifacts", str_array(h.artifacts)},
                        {"status", h.status}, {"tick", h.tick},
                        {"age", s.teamwork.tick - h.tick}});
    }
    json bs = json::object();
    for (const auto& kv : by_status) bs[kv.first] = kv.second;
    return ok({{"handoffs", rows}, {"count", rows.size()},
               {"by_status", bs}});
}
TeamworkResult crew_ownership_report_op(Scene& s, const json& op) {
    (void)op;
    std::map<std::string, std::set<std::string>> owners;
    std::set<std::string> scoped;
    for (const auto& t : s.teamwork.tasks) {
        if (t.status == "cancelled" || t.status == "done") continue;
        for (const auto& o : t.scope) {
            scoped.insert(o);
            if (!t.owner.empty()) owners[o].insert(t.owner);
        }
    }
    json rows = json::array(), multi = json::array(), unowned = json::array();
    for (const auto& o : scoped) {
        std::vector<std::string> os(owners[o].begin(), owners[o].end());
        rows.push_back({{"object", o}, {"owners", str_array(os)}});
        if (os.size() > 1) multi.push_back(o);
        if (os.empty()) unowned.push_back(o);
    }
    return ok({{"objects", rows}, {"scoped_objects", scoped.size()},
               {"multi_owner", multi}, {"unowned", unowned}});
}
TeamworkResult crew_blocked_report_op(Scene& s, const json& op) {
    (void)op;
    json rows = json::array();
    for (const auto& t : s.teamwork.tasks) {
        std::vector<std::string> pending;
        bool ready_deps = deps_done(s, t, &pending);
        bool blocked = t.status == "blocked" ||
                       ((t.status == "open" || active_status(t.status)) &&
                        !ready_deps);
        if (!blocked) continue;
        rows.push_back({{"task", t.name}, {"status", t.status},
                        {"pending_deps", str_array(pending)},
                        {"block_reason", t.block_reason},
                        {"owner", t.owner}});
    }
    return ok({{"blocked", rows}, {"blocked_count", rows.size()}});
}
TeamworkResult crew_schedule_report_op(Scene& s, const json& op) {
    (void)op;
    // Kahn topological order, priority-desc then name for ties.
    std::map<std::string, int> indeg;
    for (const auto& t : s.teamwork.tasks) {
        int d = 0;
        for (const auto& dep : t.depends_on)
            if (find_task_c(s, dep)) ++d;
        indeg[t.name] = d;
    }
    std::vector<std::string> order;
    std::set<std::string> emitted;
    while (order.size() < s.teamwork.tasks.size()) {
        const CrewTask* best = nullptr;
        for (const auto& t : s.teamwork.tasks) {
            if (emitted.count(t.name) || indeg[t.name] > 0) continue;
            if (!best || t.priority > best->priority ||
                (t.priority == best->priority && t.name < best->name))
                best = &t;
        }
        if (!best) break;  // cycle: remainder unschedulable
        emitted.insert(best->name);
        order.push_back(best->name);
        for (const auto& t : s.teamwork.tasks)
            for (const auto& dep : t.depends_on)
                if (dep == best->name) indeg[t.name]--;
    }
    json ready = json::array();
    for (const auto& t : s.teamwork.tasks)
        if (t.status == "open" && deps_done(s, t)) ready.push_back(t.name);
    return ok({{"order", str_array(order)},
               {"schedulable", order.size() == s.teamwork.tasks.size()},
               {"ready", ready}});
}
TeamworkResult crew_coverage_report_op(Scene& s, const json& op) {
    (void)op;
    std::set<std::string> scoped;
    for (const auto& t : s.teamwork.tasks)
        if (t.status != "cancelled")
            for (const auto& o : t.scope) scoped.insert(o);
    json uncovered = json::array(), covered = json::array();
    int mesh_nodes = 0;
    for (const auto& n : s.nodes) {
        if (n.type != NodeType::Mesh) continue;
        ++mesh_nodes;
        if (scoped.count(n.name)) covered.push_back(n.name);
        else uncovered.push_back(n.name);
    }
    return ok({{"mesh_nodes", mesh_nodes}, {"covered", covered},
               {"uncovered", uncovered},
               {"coverage", mesh_nodes ? static_cast<double>(covered.size()) /
                                             mesh_nodes
                                       : 1.0}});
}
TeamworkResult crew_stale_report_op(Scene& s, const json& op) {
    long threshold = static_cast<long>(num(op, "threshold", 30));
    json rows = json::array();
    for (const auto& t : s.teamwork.tasks) {
        if (!active_status(t.status)) continue;
        long idle = s.teamwork.tick - t.updated_tick;
        if (idle > threshold)
            rows.push_back({{"task", t.name}, {"owner", t.owner},
                            {"status", t.status}, {"idle_ticks", idle},
                            {"progress", t.progress}});
    }
    return ok({{"stale", rows}, {"stale_count", rows.size()},
               {"threshold", threshold}, {"tick", s.teamwork.tick}});
}
TeamworkResult crew_quality_report_op(Scene& s, const json& op) {
    (void)op;
    int done = 0, approved = 0, evidenced = 0, reviewed = 0;
    double score_sum = 0;
    int score_n = 0;
    for (const auto& t : s.teamwork.tasks) {
        if (t.status != "done") continue;
        ++done;
        if (!t.evidence.empty()) ++evidenced;
        bool any = false, appr = false;
        for (const auto& r : s.teamwork.reviews)
            if (r.task == t.name) {
                any = true;
                if (r.verdict == "approve") appr = true;
                score_sum += r.score;
                ++score_n;
            }
        if (any) ++reviewed;
        if (appr) ++approved;
    }
    return ok({{"done", done}, {"approved", approved},
               {"evidenced", evidenced}, {"reviewed", reviewed},
               {"approval_rate", done ? static_cast<double>(approved) / done
                                      : 1.0},
               {"evidence_rate", done ? static_cast<double>(evidenced) / done
                                      : 1.0},
               {"mean_review_score", score_n ? score_sum / score_n : 0.0}});
}
TeamworkResult crew_audit_op(Scene& s, const json& op) {
    (void)op;
    auto issues = audit_issues(s);
    return ok({{"issues", issues_json(issues)},
               {"issue_count", issues.size()},
               {"clean", issues.empty()}, {"tick", s.teamwork.tick}});
}
TeamworkResult crew_gate_op(Scene& s, const json& op) {
    double threshold = num(op, "threshold", 0.8);
    auto issues = audit_issues(s);
    double score = gate_score(s, issues);
    return ok({{"pass", score >= threshold}, {"score", score},
               {"threshold", threshold}, {"issues", issues_json(issues)},
               {"issue_count", issues.size()}});
}

// --- mutating ----------------------------------------------------------------
// Every mutating op advances the logical tick by one (lease and
// staleness arithmetic is deterministic, never wall-clock).

TeamworkResult crew_task_declare_op(Scene& s, const json& op) {
    std::string name = task_name_of(op);
    if (name.empty()) return fail("crew_task_declare needs task= name");
    if (find_task(s, name)) return fail("crew task '" + name + "' already exists");
    CrewTask t;
    t.name = name;
    t.title = str(op, "title", name);
    t.created_by = str(op, "created_by", str(op, "agent"));
    t.reviewer = str(op, "reviewer");
    t.scope = str_list(op, "scope");
    t.depends_on = str_list(op, "depends_on");
    t.priority = static_cast<int>(clampd(num(op, "priority", 3), 1, 5));
    t.effort = std::max(0.0, num(op, "effort", 1));
    t.lease_ticks = static_cast<long>(std::max(1.0, num(op, "lease_ticks", 50)));
    s.teamwork.tick++;
    t.updated_tick = s.teamwork.tick;
    s.teamwork.tasks.push_back(t);
    return ok(task_json(s.teamwork, s.teamwork.tasks.back()),
              "task declared");
}
TeamworkResult crew_task_remove_op(Scene& s, const json& op) {
    std::string err;
    CrewTask* t = need_task(s, op, err);
    if (!t) return fail(err);
    std::string name = t->name;
    s.teamwork.tick++;
    auto& v = s.teamwork.tasks;
    v.erase(std::remove_if(v.begin(), v.end(),
                           [&](const CrewTask& x) { return x.name == name; }),
            v.end());
    return ok({{"removed", name}, {"tasks", v.size()}});
}
TeamworkResult crew_task_copy_op(Scene& s, const json& op) {
    std::string err;
    CrewTask* t = need_task(s, op, err);
    if (!t) return fail(err);
    std::string name = str(op, "new_name", str(op, "copy_name"));
    if (name.empty()) name = t->name + "_copy";
    if (find_task(s, name)) return fail("crew task '" + name + "' already exists");
    CrewTask c = *t;
    c.name = name;
    c.owner.clear();
    c.status = "open";
    c.progress = 0;
    c.evidence.clear();
    c.claimed_tick = -1;
    s.teamwork.tick++;
    c.updated_tick = s.teamwork.tick;
    s.teamwork.tasks.push_back(c);
    return ok(task_json(s.teamwork, s.teamwork.tasks.back()), "task copied");
}
TeamworkResult crew_task_decompose_op(Scene& s, const json& op) {
    std::string err;
    CrewTask* t = need_task(s, op, err);
    if (!t) return fail(err);
    auto parts = str_list(op, "parts");
    if (parts.empty())
        return fail("crew_task_decompose needs parts=[names...]");
    for (const auto& p : parts)
        if (find_task(s, p))
            return fail("crew task '" + p + "' already exists");
    std::string parent = t->name;
    // Copy parent fields before push_back can reallocate tasks.
    std::string p_created = t->created_by, p_reviewer = t->reviewer;
    std::vector<std::string> p_scope = t->scope;
    int p_priority = t->priority;
    long p_lease = t->lease_ticks;
    double share = parts.empty() ? 0 : t->effort / parts.size();
    s.teamwork.tick++;
    json created = json::array();
    for (const auto& p : parts) {
        CrewTask c;
        c.name = p;
        c.title = p;
        c.created_by = p_created;
        c.reviewer = p_reviewer;
        c.scope = p_scope;
        c.priority = p_priority;
        c.effort = share;
        c.lease_ticks = p_lease;
        c.updated_tick = s.teamwork.tick;
        s.teamwork.tasks.push_back(c);
        created.push_back(p);
    }
    CrewTask* par = find_task(s, parent);
    par->depends_on.insert(par->depends_on.end(), parts.begin(), parts.end());
    if (par->status == "open") par->status = "blocked";
    par->updated_tick = s.teamwork.tick;
    return ok({{"parent", parent}, {"created", created},
               {"effort_each", share}, {"parent_status", par->status}},
              "task decomposed");
}
TeamworkResult crew_task_claim_op(Scene& s, const json& op) {
    std::string err;
    CrewTask* t = need_task(s, op, err);
    if (!t) return fail(err);
    std::string agent = str(op, "agent", str(op, "owner"));
    if (agent.empty()) return fail("crew_task_claim needs agent=");
    if (t->status == "done" || t->status == "cancelled")
        return fail("task '" + t->name + "' is " + t->status +
                    ", cannot claim");
    if (!t->owner.empty() && t->owner != agent &&
        !lease_expired(s.teamwork, *t))
        return fail("task '" + t->name + "' is claimed by '" + t->owner +
                    "' with a live lease");
    std::vector<std::string> pending;
    if (!deps_done(s, *t, &pending) && !op.value("force", false))
        return fail("task '" + t->name + "' dependencies not done: " +
                    pending.front());
    for (const auto& o : s.teamwork.tasks) {
        if (o.name == t->name || !active_status(o.status)) continue;
        if (o.owner.empty() || o.owner == agent) continue;
        auto ov = scope_overlap(*t, o);
        if (!ov.empty() && !op.value("force", false))
            return fail("scope conflict: '" + ov.front() +
                        "' already claimed by '" + o.owner + "' via task '" +
                        o.name + "'");
    }
    s.teamwork.tick++;
    t->owner = agent;
    t->status = "claimed";
    t->claimed_tick = s.teamwork.tick;
    if (op.contains("lease_ticks"))
        t->lease_ticks = static_cast<long>(
            std::max(1.0, num(op, "lease_ticks", 50)));
    t->updated_tick = s.teamwork.tick;
    return ok(task_json(s.teamwork, *t), "task claimed");
}
TeamworkResult crew_task_release_op(Scene& s, const json& op) {
    std::string err;
    CrewTask* t = need_task(s, op, err);
    if (!t) return fail(err);
    std::string agent = str(op, "agent");
    if (!agent.empty() && !t->owner.empty() && agent != t->owner)
        return fail("task '" + t->name + "' is owned by '" + t->owner +
                    "', only the owner releases it");
    s.teamwork.tick++;
    std::string was = t->owner;
    t->owner.clear();
    if (active_status(t->status)) t->status = "open";
    t->claimed_tick = -1;
    t->updated_tick = s.teamwork.tick;
    return ok({{"task", t->name}, {"released_by", was},
               {"status", t->status}});
}
TeamworkResult crew_task_progress_op(Scene& s, const json& op) {
    std::string err;
    CrewTask* t = need_task(s, op, err);
    if (!t) return fail(err);
    if (t->status == "done" || t->status == "cancelled")
        return fail("task '" + t->name + "' is " + t->status);
    double before = t->progress;
    s.teamwork.tick++;
    t->progress = clampd(num(op, "progress", t->progress), 0, 1);
    if (!str(op, "evidence").empty()) t->evidence = str(op, "evidence");
    if (t->status == "claimed" || t->status == "open")
        t->status = "in_progress";
    t->updated_tick = s.teamwork.tick;
    return ok({{"task", t->name}, {"progress_before", before},
               {"progress", t->progress}, {"status", t->status}});
}
TeamworkResult crew_task_complete_op(Scene& s, const json& op) {
    std::string err;
    CrewTask* t = need_task(s, op, err);
    if (!t) return fail(err);
    std::string evidence = str(op, "evidence", t->evidence);
    if (evidence.empty())
        return fail("crew_task_complete needs evidence= text; "
                    "done without evidence is refused");
    s.teamwork.tick++;
    t->evidence = evidence;
    t->progress = 1.0;
    t->status = "done";
    t->updated_tick = s.teamwork.tick;
    // Unblock dependents whose deps are now all done and who
    // carry no stated block reason.
    json unblocked = json::array();
    for (auto& o : s.teamwork.tasks)
        if (o.status == "blocked" && o.block_reason.empty() &&
            deps_done(s, o)) {
            o.status = o.owner.empty() ? "open" : "claimed";
            o.updated_tick = s.teamwork.tick;
            unblocked.push_back(o.name);
        }
    return ok({{"task", t->name}, {"status", "done"},
               {"evidence", evidence}, {"unblocked", unblocked}});
}
TeamworkResult crew_task_block_op(Scene& s, const json& op) {
    std::string err;
    CrewTask* t = need_task(s, op, err);
    if (!t) return fail(err);
    bool block = op.value("blocked", true);
    s.teamwork.tick++;
    if (block) {
        t->status = "blocked";
        t->block_reason = str(op, "reason", t->block_reason);
    } else {
        t->status = t->owner.empty() ? "open" : "claimed";
        t->block_reason.clear();
    }
    t->updated_tick = s.teamwork.tick;
    return ok({{"task", t->name}, {"status", t->status},
               {"block_reason", t->block_reason}});
}
TeamworkResult crew_review_submit_op(Scene& s, const json& op) {
    std::string err;
    CrewTask* t = need_task(s, op, err);
    if (!t) return fail(err);
    std::string reviewer = str(op, "reviewer", str(op, "agent"));
    std::string verdict = str(op, "verdict");
    if (reviewer.empty()) return fail("crew_review_submit needs reviewer=");
    if (verdict != "approve" && verdict != "request_changes" &&
        verdict != "reject")
        return fail("unknown verdict '" + verdict +
                    "' (approve|request_changes|reject)");
    if (!t->owner.empty() && reviewer == t->owner)
        return fail("self-review refused: '" + reviewer +
                    "' owns task '" + t->name + "'");
    s.teamwork.tick++;
    CrewReview r;
    r.task = t->name;
    r.reviewer = reviewer;
    r.verdict = verdict;
    r.score = clampd(num(op, "score", verdict == "approve" ? 1.0 : 0.0), 0, 1);
    r.notes = str(op, "notes");
    r.tick = s.teamwork.tick;
    s.teamwork.reviews.push_back(r);
    if (verdict == "request_changes" && t->status == "done") {
        t->status = "in_progress";
        t->progress = std::min(t->progress, 0.9);
        t->updated_tick = s.teamwork.tick;
    }
    return ok({{"task", r.task}, {"reviewer", reviewer},
               {"verdict", verdict}, {"score", r.score},
               {"task_status", t->status}},
              "review recorded");
}
TeamworkResult crew_handoff_offer_op(Scene& s, const json& op) {
    std::string err;
    CrewTask* t = need_task(s, op, err);
    if (!t) return fail(err);
    std::string to = str(op, "to", str(op, "to_agent"));
    if (to.empty()) return fail("crew_handoff_offer needs to= agent");
    std::string name = str(op, "handoff", str(op, "name"));
    if (name.empty())
        name = "handoff_" + t->name + "_" +
               std::to_string(s.teamwork.handoffs.size() + 1);
    for (const auto& h : s.teamwork.handoffs)
        if (h.name == name) return fail("handoff '" + name + "' already exists");
    s.teamwork.tick++;
    CrewHandoff h;
    h.name = name;
    h.from_agent = str(op, "from", t->owner);
    h.to_agent = to;
    h.task = t->name;
    h.summary = str(op, "summary");
    h.artifacts = str_list(op, "artifacts");
    h.tick = s.teamwork.tick;
    s.teamwork.handoffs.push_back(h);
    return ok({{"handoff", name}, {"task", h.task}, {"from", h.from_agent},
               {"to", to}, {"status", "offered"},
               {"artifacts", str_array(h.artifacts)}},
              "handoff offered");
}
TeamworkResult crew_handoff_accept_op(Scene& s, const json& op) {
    std::string name = str(op, "handoff", str(op, "name"));
    bool accept = op.value("accept", true);
    for (auto& h : s.teamwork.handoffs) {
        if (h.name != name) continue;
        if (h.status != "offered")
            return fail("handoff '" + name + "' is already " + h.status);
        std::string agent = str(op, "agent", h.to_agent);
        if (agent != h.to_agent)
            return fail("handoff '" + name + "' is addressed to '" +
                        h.to_agent + "', not '" + agent + "'");
        s.teamwork.tick++;
        h.status = accept ? "accepted" : "declined";
        std::string new_owner;
        if (accept) {
            if (CrewTask* t = find_task(s, h.task)) {
                t->owner = h.to_agent;
                if (t->status == "open") t->status = "claimed";
                t->claimed_tick = s.teamwork.tick;
                t->updated_tick = s.teamwork.tick;
                new_owner = t->owner;
            }
        }
        return ok({{"handoff", name}, {"status", h.status},
                   {"task", h.task}, {"owner", new_owner}});
    }
    return fail("unknown handoff '" + name + "'");
}
TeamworkResult crew_consensus_vote_op(Scene& s, const json& op) {
    std::string topic = str(op, "topic");
    std::string voter = str(op, "voter", str(op, "agent"));
    std::string choice = str(op, "choice");
    if (topic.empty() || voter.empty() || choice.empty())
        return fail("crew_consensus_vote needs topic=, voter=, choice=");
    s.teamwork.tick++;
    CrewVote v;
    v.topic = topic;
    v.voter = voter;
    v.choice = choice;
    v.weight = std::max(0.0, num(op, "weight", 1));
    v.tick = s.teamwork.tick;
    s.teamwork.votes.push_back(v);
    return ok({{"topic", topic}, {"voter", voter}, {"choice", choice},
               {"weight", v.weight}},
              "vote recorded (latest per voter counts)");
}
TeamworkResult crew_lease_extend_op(Scene& s, const json& op) {
    std::string err;
    CrewTask* t = need_task(s, op, err);
    if (!t) return fail(err);
    if (!active_status(t->status))
        return fail("task '" + t->name + "' is " + t->status +
                    ", no live lease to extend");
    long before = t->lease_ticks;
    s.teamwork.tick++;
    t->lease_ticks += static_cast<long>(std::max(1.0, num(op, "ticks", 50)));
    t->updated_tick = s.teamwork.tick;
    return ok({{"task", t->name}, {"lease_ticks_before", before},
               {"lease_ticks", t->lease_ticks},
               {"expired", lease_expired(s.teamwork, *t)}});
}
TeamworkResult crew_reassign_op(Scene& s, const json& op) {
    std::string err;
    CrewTask* t = need_task(s, op, err);
    if (!t) return fail(err);
    std::string to = str(op, "to", str(op, "agent"));
    if (to.empty()) return fail("crew_reassign needs to= agent");
    s.teamwork.tick++;
    std::string was = t->owner;
    t->owner = to;
    if (t->status == "open") t->status = "claimed";
    t->claimed_tick = s.teamwork.tick;
    t->updated_tick = s.teamwork.tick;
    return ok({{"task", t->name}, {"from", was}, {"to", to},
               {"reason", str(op, "reason")}, {"status", t->status}});
}
TeamworkResult crew_repair_pass_op(Scene& s, const json& op) {
    (void)op;
    auto before = audit_issues(s);
    s.teamwork.tick++;
    json actions = json::array();
    // Release expired leases back to open.
    for (auto& t : s.teamwork.tasks)
        if (lease_expired(s.teamwork, t)) {
            actions.push_back("released expired lease on '" + t.name +
                              "' (was '" + t.owner + "')");
            t.owner.clear();
            t.status = "open";
            t.claimed_tick = -1;
            t.updated_tick = s.teamwork.tick;
        }
    // Unblock tasks whose dependencies are done and no reason.
    for (auto& t : s.teamwork.tasks)
        if (t.status == "blocked" && t.block_reason.empty() &&
            deps_done(s, t)) {
            t.status = t.owner.empty() ? "open" : "claimed";
            t.updated_tick = s.teamwork.tick;
            actions.push_back("unblocked '" + t.name + "'");
        }
    // Resolve scope conflicts: lower priority (then later claim)
    // releases; the work is not lost, the task reopens.
    for (size_t i = 0; i < s.teamwork.tasks.size(); ++i)
        for (size_t j = i + 1; j < s.teamwork.tasks.size(); ++j) {
            CrewTask& a = s.teamwork.tasks[i];
            CrewTask& b = s.teamwork.tasks[j];
            if (!active_status(a.status) || !active_status(b.status)) continue;
            if (a.owner.empty() || a.owner == b.owner) continue;
            if (scope_overlap(a, b).empty()) continue;
            CrewTask& loser = (a.priority != b.priority)
                                  ? (a.priority < b.priority ? a : b)
                                  : (a.claimed_tick > b.claimed_tick ? a : b);
            actions.push_back("released scope-conflicting '" + loser.name +
                              "' (was '" + loser.owner + "')");
            loser.owner.clear();
            loser.status = "open";
            loser.claimed_tick = -1;
            loser.updated_tick = s.teamwork.tick;
        }
    auto after = audit_issues(s);
    return ok({{"issues_before", before.size()},
               {"issues_after", after.size()},
               {"actions", actions},
               {"remaining", issues_json(after)},
               {"score_before", gate_score(s, before)},
               {"score_after", gate_score(s, after)}},
              "crew repair pass");
}

}  // namespace kiln
