#include "core/field_objectives.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void requireCheck(bool condition, const char* expr, int line) {
    if (!condition) {
        throw std::runtime_error("field_objectives test failed at line " +
                                 std::to_string(line) + ": " + expr);
    }
}

void requireNearCheck(double actual, double expected, double tol, const char* expr, int line) {
    if (!std::isfinite(actual) || !std::isfinite(expected) ||
        std::abs(actual - expected) > tol) {
        std::ostringstream oss;
        oss << "field_objectives near check failed at line " << line
            << " (" << expr << "): actual=" << actual
            << " expected=" << expected << " tol=" << tol;
        throw std::runtime_error(oss.str());
    }
}

#define FO_REQUIRE(cond) requireCheck((cond), #cond, __LINE__)
#define FO_REQUIRE_NEAR(actual, expected, tol) \
    requireNearCheck((actual), (expected), (tol), #actual, __LINE__)

pp::FieldTargetEvent makeEvent(pp::ActorId id,
                               std::string speciesTag,
                               pp::TargetSex sex,
                               float weight,
                               pp::TargetOutcome outcome,
                               std::string groupTag = {}) {
    pp::FieldTargetEvent ev{};
    ev.target.actorId = id;
    ev.target.speciesTag = std::move(speciesTag);
    ev.target.sex = sex;
    ev.target.weight = weight;
    ev.target.groupTag = std::move(groupTag);
    ev.outcome = outcome;
    return ev;
}

void verifySummaryInvariants(const pp::HuntSummary& s) {
    FO_REQUIRE(s.uniqueTargetsTaken == s.recordedTakes.size());
    FO_REQUIRE(s.defeatedCount + s.sedatedCount == s.uniqueTargetsTaken);
    FO_REQUIRE(s.objectiveCreditedCount + s.nonObjectiveTakeCount == s.uniqueTargetsTaken);
    FO_REQUIRE(s.totalEventsSubmitted >=
               s.acceptedEvents + s.duplicateEventsIgnored + s.invalidEventsIgnored +
                   s.postCompletionEventsIgnored);

    std::size_t tallyTotal = 0u;
    std::size_t tallyDefeated = 0u;
    std::size_t tallySedated = 0u;
    for (const auto& t : s.speciesTallies) {
        FO_REQUIRE(t.defeatedCount + t.sedatedCount == t.totalTaken);
        tallyTotal += t.totalTaken;
        tallyDefeated += t.defeatedCount;
        tallySedated += t.sedatedCount;
    }
    FO_REQUIRE(tallyTotal == s.uniqueTargetsTaken);
    FO_REQUIRE(tallyDefeated == s.defeatedCount);
    FO_REQUIRE(tallySedated == s.sedatedCount);
}

void testIdentityFilteringAndProgress() {
    // 1. Custom non-dinosaur tags + alias normalization + sex/weight/group filters.
    {
        pp::FieldMissionConfig cfg{};
        cfg.missionId = "custom_01";
        cfg.missionName = "Highland Survey";
        cfg.mapName = "valley";
        cfg.autoCompleteOnRequiredMet = false; // Allow continuing for optional goals before extraction

        pp::FieldObjectiveSpec req1{};
        req1.id = "elk_bull";
        req1.label = "Tag 1 heavy male HighlandElk";
        req1.role = pp::ObjectiveRole::Required;
        req1.filter.speciesTag = "HighlandElk";
        req1.filter.groupTag = "Alpha";
        req1.filter.sex = pp::TargetSexReq::Male;
        req1.filter.minWeight = 600.0f;
        req1.filter.maxWeight = 900.0f;
        req1.outcomeReq = pp::ObjectiveOutcomeReq::SedatedOnly;
        req1.targetCount = 1u;
        req1.reward = 500;
        cfg.objectives.push_back(req1);

        pp::FieldObjectiveSpec opt1{};
        opt1.id = "iguanodon_bonus";
        opt1.label = "Optional Iguanodon";
        opt1.role = pp::ObjectiveRole::Optional;
        opt1.filter.speciesTag = "Iguanodon";
        opt1.outcomeReq = pp::ObjectiveOutcomeReq::Any;
        opt1.targetCount = 1u;
        opt1.reward = 250;
        cfg.objectives.push_back(opt1);

        pp::FieldMissionTracker tracker(cfg);
        FO_REQUIRE(tracker.isValid());
        FO_REQUIRE(tracker.status() == pp::MissionStatus::Active);
        FO_REQUIRE(!tracker.allRequiredCompleted());

        // Wrong sex -> accepted into log as non-objective take, 0 credits.
        auto r1 = tracker.recordTargetEvent(
            makeEvent(1u, "highlandelk", pp::TargetSex::Female, 700.0f, pp::TargetOutcome::Sedated, "alpha"));
        FO_REQUIRE(r1.disposition == pp::TargetEventDisposition::Accepted);
        FO_REQUIRE(r1.creditedObjectiveIndices.empty());

        // Below minWeight -> no credit.
        auto r2 = tracker.recordTargetEvent(
            makeEvent(2u, "HighlandElk", pp::TargetSex::Male, 599.0f, pp::TargetOutcome::Sedated, "Alpha"));
        FO_REQUIRE(r2.creditedObjectiveIndices.empty());

        // Above maxWeight -> no credit.
        auto r3 = tracker.recordTargetEvent(
            makeEvent(3u, "HighlandElk", pp::TargetSex::Male, 901.0f, pp::TargetOutcome::Sedated, "Alpha"));
        FO_REQUIRE(r3.creditedObjectiveIndices.empty());

        // Wrong groupTag -> no credit.
        auto r4 = tracker.recordTargetEvent(
            makeEvent(4u, "HighlandElk", pp::TargetSex::Male, 750.0f, pp::TargetOutcome::Sedated, "juvenile"));
        FO_REQUIRE(r4.creditedObjectiveIndices.empty());

        // Wrong outcome (Defeated instead of Sedated) -> no credit (failOnWrongOutcome=false).
        auto r5 = tracker.recordTargetEvent(
            makeEvent(5u, "HighlandElk", pp::TargetSex::Male, 750.0f, pp::TargetOutcome::Defeated, "Alpha"));
        FO_REQUIRE(r5.creditedObjectiveIndices.empty());
        FO_REQUIRE(tracker.status() == pp::MissionStatus::Active);

        // Exact match -> completes required objective; mission stays Active until extraction.
        auto r6 = tracker.recordTargetEvent(
            makeEvent(6u, "highlandelk", pp::TargetSex::Male, 600.0f, pp::TargetOutcome::Sedated, "ALPHA"));
        FO_REQUIRE(r6.creditedObjectiveIndices.size() == 1u && r6.creditedObjectiveIndices[0] == 0u);
        FO_REQUIRE(tracker.allRequiredCompleted());
        FO_REQUIRE(tracker.status() == pp::MissionStatus::Active);

        // Optional objective matched via species alias "Iguanadon" -> "Iguanodon" and enum fallback!
        pp::FieldTargetEvent aliasEv{};
        aliasEv.target.actorId = 7u;
        aliasEv.target.speciesTag = "Iguanadon";
        aliasEv.outcome = pp::TargetOutcome::Defeated;
        auto r7 = tracker.recordTargetEvent(aliasEv);
        FO_REQUIRE(r7.creditedObjectiveIndices.size() == 1u && r7.creditedObjectiveIndices[0] == 1u);

        // Extraction succeeds with both required + optional rewards.
        FO_REQUIRE(tracker.completeExtraction());
        FO_REQUIRE(tracker.status() == pp::MissionStatus::Succeeded);
        const pp::HuntSummary sum = tracker.summary();
        verifySummaryInvariants(sum);
        FO_REQUIRE(sum.earnedReward == 750);
        FO_REQUIRE(sum.maxPossibleReward == 750);
        FO_REQUIRE(sum.completedRequiredObjectives == 1u);
        FO_REQUIRE(sum.completedOptionalObjectives == 1u);
    }

    // 2. FirstMatching vs AllMatching allocation policy + DinosaurSpecies enum fallback.
    {
        pp::FieldMissionConfig cfg{};
        cfg.missionId = "alloc_first";
        cfg.allocationPolicy = pp::ObjectiveAllocationPolicy::FirstMatching;

        pp::FieldObjectiveSpec o1{};
        o1.id = "o1";
        o1.filter.speciesTag = "Utahraptor";
        o1.targetCount = 1u;
        cfg.objectives.push_back(o1);

        pp::FieldObjectiveSpec o2{};
        o2.id = "o2";
        o2.filter.speciesTag = "Utahraptor";
        o2.targetCount = 1u;
        cfg.objectives.push_back(o2);

        pp::FieldMissionTracker firstTracker(cfg);
        pp::FieldTargetEvent evEnumOnly{};
        evEnumOnly.target.actorId = 10u;
        evEnumOnly.target.species = pp::DinosaurSpecies::Utahraptor; // Empty speciesTag -> enum fallback
        evEnumOnly.outcome = pp::TargetOutcome::Defeated;

        auto rA = firstTracker.recordTargetEvent(evEnumOnly);
        FO_REQUIRE(rA.creditedObjectiveIndices.size() == 1u && rA.creditedObjectiveIndices[0] == 0u);
        FO_REQUIRE(firstTracker.status() == pp::MissionStatus::Active);

        evEnumOnly.target.actorId = 11u;
        auto rB = firstTracker.recordTargetEvent(evEnumOnly);
        FO_REQUIRE(rB.creditedObjectiveIndices.size() == 1u && rB.creditedObjectiveIndices[0] == 1u);
        FO_REQUIRE(firstTracker.status() == pp::MissionStatus::Succeeded);

        // Same config with AllMatching completes both objectives on a single take.
        cfg.missionId = "alloc_all";
        cfg.allocationPolicy = pp::ObjectiveAllocationPolicy::AllMatching;
        pp::FieldMissionTracker allTracker(cfg);
        evEnumOnly.target.actorId = 10u;
        auto rAll = allTracker.recordTargetEvent(evEnumOnly);
        FO_REQUIRE(rAll.creditedObjectiveIndices.size() == 2u);
        FO_REQUIRE(allTracker.status() == pp::MissionStatus::Succeeded);
    }
}

void testDeduplicationAndEscalation() {
    // 1. OncePerActor with ActorId (including ActorId == 0) and actorKey fallback.
    {
        pp::FieldMissionConfig cfg{};
        cfg.missionId = "dedup_once";
        cfg.deduplicationMode = pp::DeduplicationMode::OncePerActor;

        pp::FieldObjectiveSpec obj{};
        obj.id = "hunt_2";
        obj.filter.speciesTag = "TRex";
        obj.targetCount = 2u;
        cfg.objectives.push_back(obj);

        pp::FieldMissionTracker tracker(cfg);

        // ActorId == 0 is valid and tracked.
        auto r0 = tracker.recordTargetEvent(
            makeEvent(0u, "TRex", pp::TargetSex::Male, 12000.0f, pp::TargetOutcome::Sedated));
        FO_REQUIRE(r0.disposition == pp::TargetEventDisposition::Accepted);
        FO_REQUIRE(tracker.hasRecordedActor(0u));

        // Duplicate ActorId == 0 (same outcome and different outcome) both ignored in OncePerActor.
        auto r0Dup1 = tracker.recordTargetEvent(
            makeEvent(0u, "TRex", pp::TargetSex::Male, 12000.0f, pp::TargetOutcome::Sedated));
        FO_REQUIRE(r0Dup1.disposition == pp::TargetEventDisposition::DuplicateIgnored);
        auto r0Dup2 = tracker.recordTargetEvent(
            makeEvent(0u, "TRex", pp::TargetSex::Male, 12000.0f, pp::TargetOutcome::Defeated));
        FO_REQUIRE(r0Dup2.disposition == pp::TargetEventDisposition::DuplicateIgnored);
        FO_REQUIRE(tracker.status() == pp::MissionStatus::Active);

        // ActorKey fallback (actorId == kInvalidActorId), case-insensitive & trimmed.
        pp::FieldTargetEvent keyEv{};
        keyEv.target.actorId = pp::kInvalidActorId;
        keyEv.target.actorKey = " Dino-TRex9 ";
        keyEv.target.speciesTag = "Tyrannosaurus"; // alias -> TRex
        keyEv.outcome = pp::TargetOutcome::Defeated;

        // First duplicate check before completion: use a 3-target mission or check after 2nd completes.
        auto rKey = tracker.recordTargetEvent(keyEv);
        FO_REQUIRE(rKey.disposition == pp::TargetEventDisposition::Accepted);
        FO_REQUIRE(tracker.hasRecordedActorKey("dino-trex9"));
        FO_REQUIRE(tracker.status() == pp::MissionStatus::Succeeded);

        const pp::HuntSummary s = tracker.summary();
        verifySummaryInvariants(s);
        FO_REQUIRE(s.uniqueTargetsTaken == 2u);
        FO_REQUIRE(s.duplicateEventsIgnored == 2u);
        FO_REQUIRE(s.speciesTallies.size() == 1u);
        FO_REQUIRE(s.speciesTallies[0].speciesTag == "TRex");
        FO_REQUIRE(s.speciesTallies[0].totalTaken == 2u);
    }

    // 2. ActorKey deduplication while active.
    {
        pp::FieldMissionConfig cfg{};
        cfg.missionId = "dedup_key";
        pp::FieldObjectiveSpec obj{};
        obj.id = "two_raptors";
        obj.filter.speciesTag = "Utahraptor";
        obj.targetCount = 2u;
        cfg.objectives.push_back(obj);

        pp::FieldMissionTracker tracker(cfg);
        pp::FieldTargetEvent ev{};
        ev.target.actorKey = "Dino-Utahraptor0";
        ev.target.speciesTag = "Utahraptor";
        ev.outcome = pp::TargetOutcome::Defeated;

        FO_REQUIRE(tracker.recordTargetEvent(ev).disposition == pp::TargetEventDisposition::Accepted);
        ev.target.actorKey = "  DINO-UTAHRAPTOR0  ";
        FO_REQUIRE(tracker.recordTargetEvent(ev).disposition == pp::TargetEventDisposition::DuplicateIgnored);
        FO_REQUIRE(tracker.status() == pp::MissionStatus::Active);
        FO_REQUIRE(tracker.summary().objectives[0].currentCount == 1u);
    }

    // 3. AllowSedatedToDefeatedTransition: revokes SedatedOnly credit, prevents double-count,
    //    and triggers failOnWrongOutcome when enabled.
    {
        pp::FieldMissionConfig cfg{};
        cfg.missionId = "escalate_revoke";
        cfg.deduplicationMode = pp::DeduplicationMode::AllowSedatedToDefeatedTransition;

        pp::FieldObjectiveSpec obj{};
        obj.id = "capture_2_alive";
        obj.filter.speciesTag = "Troodon";
        obj.outcomeReq = pp::ObjectiveOutcomeReq::SedatedOnly;
        obj.failOnWrongOutcome = false;
        obj.targetCount = 2u;
        cfg.objectives.push_back(obj);

        pp::FieldMissionTracker tracker(cfg);
        auto r1 = tracker.recordTargetEvent(
            makeEvent(50u, "Troodon", pp::TargetSex::Male, 100.0f, pp::TargetOutcome::Sedated));
        FO_REQUIRE(r1.disposition == pp::TargetEventDisposition::Accepted);
        FO_REQUIRE(tracker.summary().objectives[0].currentCount == 1u);

        // Re-sedating same actor after wake-up must still be deduplicated!
        auto r1Again = tracker.recordTargetEvent(
            makeEvent(50u, "Troodon", pp::TargetSex::Male, 100.0f, pp::TargetOutcome::Sedated));
        FO_REQUIRE(r1Again.disposition == pp::TargetEventDisposition::DuplicateIgnored);
        FO_REQUIRE(tracker.summary().objectives[0].currentCount == 1u);

        // Killing the sedated actor revokes its SedatedOnly credit without double-counting unique takes.
        auto rEsc = tracker.recordTargetEvent(
            makeEvent(50u, "Troodon", pp::TargetSex::Male, 100.0f, pp::TargetOutcome::Defeated));
        FO_REQUIRE(rEsc.disposition == pp::TargetEventDisposition::EscalatedToDefeated);
        FO_REQUIRE(rEsc.revokedObjectiveIndices.size() == 1u && rEsc.revokedObjectiveIndices[0] == 0u);
        FO_REQUIRE(tracker.status() == pp::MissionStatus::Active);

        const pp::HuntSummary sum = tracker.summary();
        verifySummaryInvariants(sum);
        FO_REQUIRE(sum.uniqueTargetsTaken == 1u);
        FO_REQUIRE(sum.defeatedCount == 1u);
        FO_REQUIRE(sum.sedatedCount == 0u);
        FO_REQUIRE(sum.objectives[0].currentCount == 0u);
        FO_REQUIRE(sum.recordedTakes[0].escalatedFromSedated);

        // Subsequent event on already-Defeated actor is strictly ignored.
        auto rAfterDefeat = tracker.recordTargetEvent(
            makeEvent(50u, "Troodon", pp::TargetSex::Male, 100.0f, pp::TargetOutcome::Defeated));
        FO_REQUIRE(rAfterDefeat.disposition == pp::TargetEventDisposition::DuplicateIgnored);
    }

    // 4. Escalation on strict SedatedOnly (failOnWrongOutcome=true) fails mission,
    //    while escalation on an Any objective retains its single credit without double-counting.
    {
        pp::FieldMissionConfig strictCfg{};
        strictCfg.missionId = "escalate_fail";
        strictCfg.deduplicationMode = pp::DeduplicationMode::AllowSedatedToDefeatedTransition;
        pp::FieldObjectiveSpec strictObj{};
        strictObj.id = "alive_2";
        strictObj.filter.speciesTag = "Troodon";
        strictObj.outcomeReq = pp::ObjectiveOutcomeReq::SedatedOnly;
        strictObj.failOnWrongOutcome = true;
        strictObj.targetCount = 2u;
        strictCfg.objectives.push_back(strictObj);

        pp::FieldMissionTracker strictTracker(strictCfg);
        FO_REQUIRE(strictTracker.recordTargetEvent(
                       makeEvent(77u, "Troodon", pp::TargetSex::Female, 95.0f, pp::TargetOutcome::Sedated))
                       .disposition == pp::TargetEventDisposition::Accepted);
        auto failEsc = strictTracker.recordTargetEvent(
            makeEvent(77u, "Troodon", pp::TargetSex::Female, 95.0f, pp::TargetOutcome::Defeated));
        FO_REQUIRE(failEsc.disposition == pp::TargetEventDisposition::EscalatedToDefeated);
        FO_REQUIRE(failEsc.revokedObjectiveIndices.size() == 1u);
        FO_REQUIRE(failEsc.failedObjectiveIndices.size() == 1u);
        FO_REQUIRE(strictTracker.status() == pp::MissionStatus::Failed);
        FO_REQUIRE(strictTracker.failureReason() == pp::MissionFailureReason::WrongOutcome);

        // Any-outcome objective keeps single credit across Sedated -> Defeated.
        pp::FieldMissionConfig anyCfg{};
        anyCfg.missionId = "escalate_any";
        anyCfg.deduplicationMode = pp::DeduplicationMode::AllowSedatedToDefeatedTransition;
        pp::FieldObjectiveSpec anyObj{};
        anyObj.id = "any_2";
        anyObj.filter.speciesTag = "Troodon";
        anyObj.outcomeReq = pp::ObjectiveOutcomeReq::Any;
        anyObj.targetCount = 2u;
        anyCfg.objectives.push_back(anyObj);

        pp::FieldMissionTracker anyTracker(anyCfg);
        FO_REQUIRE(anyTracker.recordTargetEvent(
                       makeEvent(88u, "Troodon", pp::TargetSex::Male, 90.0f, pp::TargetOutcome::Sedated))
                       .creditedObjectiveIndices.size() == 1u);
        auto escAny = anyTracker.recordTargetEvent(
            makeEvent(88u, "Troodon", pp::TargetSex::Male, 90.0f, pp::TargetOutcome::Defeated));
        FO_REQUIRE(escAny.disposition == pp::TargetEventDisposition::EscalatedToDefeated);
        FO_REQUIRE(escAny.revokedObjectiveIndices.empty());
        FO_REQUIRE(escAny.creditedObjectiveIndices.empty());
        FO_REQUIRE(anyTracker.status() == pp::MissionStatus::Active);
        FO_REQUIRE(anyTracker.summary().objectives[0].currentCount == 1u);
    }
}

void testFailureModesAndTimers() {
    // 1. Prohibited target threshold (targetCount = 2) and honored prohibition on win.
    {
        pp::FieldMissionConfig cfg{};
        cfg.missionId = "prohibit_test";

        pp::FieldObjectiveSpec req{};
        req.id = "hunt_raptor";
        req.role = pp::ObjectiveRole::Required;
        req.filter.speciesTag = "Utahraptor";
        req.targetCount = 1u;
        req.reward = 300;
        cfg.objectives.push_back(req);

        pp::FieldObjectiveSpec prohib{};
        prohib.id = "no_gastonia_kills";
        prohib.role = pp::ObjectiveRole::Prohibited;
        prohib.filter.speciesTag = "Gastonia";
        prohib.outcomeReq = pp::ObjectiveOutcomeReq::DefeatedOnly;
        prohib.targetCount = 2u; // Fail on 2nd lethal Gastonia take
        prohib.reward = 100;     // Clean-hunt bonus if mission succeeds without failing this rule
        cfg.objectives.push_back(prohib);

        pp::FieldMissionTracker tracker(cfg);

        // Sedating a Gastonia does not violate DefeatedOnly prohibition.
        FO_REQUIRE(tracker.recordTargetEvent(
                       makeEvent(1u, "Gastonia", pp::TargetSex::Male, 500.0f, pp::TargetOutcome::Sedated))
                       .failedObjectiveIndices.empty());
        FO_REQUIRE(tracker.summary().violationCount == 0u);

        // 1st lethal Gastonia increments violation to 1/2 (still Active).
        FO_REQUIRE(tracker.recordTargetEvent(
                       makeEvent(2u, "Gastonia", pp::TargetSex::Male, 500.0f, pp::TargetOutcome::Defeated))
                       .failedObjectiveIndices.empty());
        FO_REQUIRE(tracker.status() == pp::MissionStatus::Active);
        FO_REQUIRE(tracker.summary().violationCount == 1u);

        // 2nd lethal Gastonia hits threshold 2/2 -> Mission Failed!
        auto rFail = tracker.recordTargetEvent(
            makeEvent(3u, "Gastonia", pp::TargetSex::Female, 500.0f, pp::TargetOutcome::Defeated));
        FO_REQUIRE(rFail.failedObjectiveIndices.size() == 1u && rFail.failedObjectiveIndices[0] == 1u);
        FO_REQUIRE(tracker.status() == pp::MissionStatus::Failed);
        FO_REQUIRE(tracker.failureReason() == pp::MissionFailureReason::ProhibitedTarget);

        // Post-completion freeze: further events and time advance do not mutate state.
        auto rFrozen = tracker.recordTargetEvent(
            makeEvent(4u, "Utahraptor", pp::TargetSex::Male, 600.0f, pp::TargetOutcome::Defeated));
        FO_REQUIRE(rFrozen.disposition == pp::TargetEventDisposition::MissionAlreadyEnded);
        FO_REQUIRE(!tracker.advanceTime(10.0));
        FO_REQUIRE_NEAR(tracker.elapsedSeconds(), 0.0, 1e-9);
        FO_REQUIRE(tracker.summary().postCompletionEventsIgnored == 1u);

        // Reset replays cleanly and completing required honors the prohibition for bonus reward.
        tracker.reset();
        FO_REQUIRE(tracker.status() == pp::MissionStatus::Active);
        FO_REQUIRE(tracker.recordTargetEvent(
                       makeEvent(10u, "Utahraptor", pp::TargetSex::Male, 600.0f, pp::TargetOutcome::Defeated))
                       .missionStatus == pp::MissionStatus::Succeeded);
        const pp::HuntSummary winSum = tracker.summary();
        verifySummaryInvariants(winSum);
        FO_REQUIRE(winSum.objectives[1].status == pp::ObjectiveStatus::Completed);
        FO_REQUIRE(winSum.earnedReward == 400);
    }

    // 2. Coexisting DefeatedOnly + strict SedatedOnly for the same species:
    //    killing a target credits DefeatedOnly without triggering failOnWrongOutcome on SedatedOnly!
    {
        pp::FieldMissionConfig cfg{};
        cfg.missionId = "mixed_outcome";

        pp::FieldObjectiveSpec killOne{};
        killOne.id = "kill_one";
        killOne.filter.speciesTag = "Utahraptor";
        killOne.outcomeReq = pp::ObjectiveOutcomeReq::DefeatedOnly;
        killOne.targetCount = 1u;
        cfg.objectives.push_back(killOne);

        pp::FieldObjectiveSpec captureOne{};
        captureOne.id = "capture_one";
        captureOne.filter.speciesTag = "Utahraptor";
        captureOne.outcomeReq = pp::ObjectiveOutcomeReq::SedatedOnly;
        captureOne.failOnWrongOutcome = true;
        captureOne.targetCount = 1u;
        cfg.objectives.push_back(captureOne);

        pp::FieldMissionTracker tracker(cfg);
        auto r1 = tracker.recordTargetEvent(
            makeEvent(1u, "Utahraptor", pp::TargetSex::Male, 500.0f, pp::TargetOutcome::Defeated));
        FO_REQUIRE(r1.creditedObjectiveIndices.size() == 1u && r1.creditedObjectiveIndices[0] == 0u);
        FO_REQUIRE(r1.failedObjectiveIndices.empty());
        FO_REQUIRE(tracker.status() == pp::MissionStatus::Active);

        // Now killOne is Completed; killing a 2nd Utahraptor has no matching DefeatedOnly objective,
        // so it fails captureOne via failOnWrongOutcome!
        auto r2 = tracker.recordTargetEvent(
            makeEvent(2u, "Utahraptor", pp::TargetSex::Male, 500.0f, pp::TargetOutcome::Defeated));
        FO_REQUIRE(r2.failedObjectiveIndices.size() == 1u && r2.failedObjectiveIndices[0] == 1u);
        FO_REQUIRE(tracker.status() == pp::MissionStatus::Failed);
        FO_REQUIRE(tracker.failureReason() == pp::MissionFailureReason::WrongOutcome);
    }

    // 3. Per-objective timers (Optional expires without failing mission; Prohibited clears on expiry)
    //    and mission-wide timer expiry.
    {
        pp::FieldMissionConfig cfg{};
        cfg.missionId = "timers";
        cfg.missionTimeLimitSeconds = 120.0;

        pp::FieldObjectiveSpec req{};
        req.id = "req_dino";
        req.role = pp::ObjectiveRole::Required;
        req.filter.speciesTag = "Triceratops";
        req.targetCount = 1u;
        cfg.objectives.push_back(req);

        pp::FieldObjectiveSpec opt{};
        opt.id = "speed_bonus";
        opt.role = pp::ObjectiveRole::Optional;
        opt.filter.speciesTag = "Troodon";
        opt.targetCount = 1u;
        opt.timeLimitSeconds = 30.0;
        cfg.objectives.push_back(opt);

        pp::FieldObjectiveSpec tempNoKill{};
        tempNoKill.id = "ceasefire_60s";
        tempNoKill.role = pp::ObjectiveRole::Prohibited;
        tempNoKill.filter.speciesTag = "Gastonia";
        tempNoKill.timeLimitSeconds = 60.0;
        cfg.objectives.push_back(tempNoKill);

        pp::FieldMissionTracker tracker(cfg);
        FO_REQUIRE(!tracker.advanceTime(35.0)); // Optional expires, mission stays Active
        FO_REQUIRE(tracker.status() == pp::MissionStatus::Active);
        FO_REQUIRE(tracker.summary().objectives[1].status == pp::ObjectiveStatus::Failed);
        FO_REQUIRE(tracker.summary().objectives[1].failureReason ==
                   pp::ObjectiveFailureReason::TimeExpired);

        FO_REQUIRE(!tracker.advanceTime(30.0)); // Elapsed 65s -> ceasefire_60s Completed
        FO_REQUIRE(tracker.summary().objectives[2].status == pp::ObjectiveStatus::Completed);
        // Taking Gastonia after temporary prohibition ended does not fail mission.
        FO_REQUIRE(tracker.recordTargetEvent(
                       makeEvent(9u, "Gastonia", pp::TargetSex::Male, 400.0f, pp::TargetOutcome::Defeated))
                       .missionStatus == pp::MissionStatus::Active);

        FO_REQUIRE_NEAR(tracker.summary().remainingTimeSeconds, 55.0, 1e-9);
        FO_REQUIRE(tracker.advanceTime(60.0)); // Elapsed 125s >= 120s -> Mission Failed
        FO_REQUIRE(tracker.status() == pp::MissionStatus::Failed);
        FO_REQUIRE(tracker.failureReason() == pp::MissionFailureReason::TimeExpired);
        FO_REQUIRE(tracker.summary().objectives[0].status == pp::ObjectiveStatus::Failed);
        FO_REQUIRE_NEAR(tracker.summary().remainingTimeSeconds, 0.0, 1e-9);
    }

    // 4. Unauthorized target limit, explicit failMission, and incomplete extraction abort.
    {
        pp::FieldMissionConfig cfg{};
        cfg.missionId = "unauth_limit";
        cfg.maxUnauthorizedTakes = 1u;
        pp::FieldObjectiveSpec req{};
        req.id = "req_trex";
        req.filter.speciesTag = "TRex";
        req.targetCount = 1u;
        cfg.objectives.push_back(req);

        pp::FieldMissionTracker tracker(cfg);
        FO_REQUIRE(tracker.recordTargetEvent(
                       makeEvent(1u, "Gastonia", pp::TargetSex::Male, 400.0f, pp::TargetOutcome::Defeated))
                       .missionStatus == pp::MissionStatus::Active);
        FO_REQUIRE(tracker.recordTargetEvent(
                       makeEvent(2u, "Gastonia", pp::TargetSex::Female, 400.0f, pp::TargetOutcome::Defeated))
                       .failureReason == pp::MissionFailureReason::UnauthorizedTargetLimit);
        FO_REQUIRE(tracker.status() == pp::MissionStatus::Failed);

        tracker.reset();
        FO_REQUIRE(tracker.failMission(pp::MissionFailureReason::HunterDowned, "ambushed"));
        FO_REQUIRE(tracker.status() == pp::MissionStatus::Failed);
        FO_REQUIRE(tracker.failureReason() == pp::MissionFailureReason::HunterDowned);
        FO_REQUIRE(tracker.failureDetail() == "ambushed");

        tracker.reset();
        FO_REQUIRE(!tracker.completeExtraction(false));
        FO_REQUIRE(tracker.status() == pp::MissionStatus::Active);
        FO_REQUIRE(tracker.completeExtraction(true));
        FO_REQUIRE(tracker.status() == pp::MissionStatus::Failed);
        FO_REQUIRE(tracker.failureReason() == pp::MissionFailureReason::Aborted);
    }
}

void testHuntSummaryAndDeterminism() {
    auto runScenario = []() -> pp::HuntSummary {
        pp::FieldMissionConfig cfg{};
        cfg.missionId = "det_01";
        cfg.missionName = "Deterministic Run";
        cfg.mapName = "cretaceous13";
        cfg.missionTimeLimitSeconds = 300.0;

        pp::FieldObjectiveSpec o1{};
        o1.id = "raptor_2";
        o1.filter.speciesTag = "Utahraptor";
        o1.outcomeReq = pp::ObjectiveOutcomeReq::DefeatedOnly;
        o1.targetCount = 2u;
        o1.reward = 1000;
        cfg.objectives.push_back(o1);

        pp::FieldObjectiveSpec o2{};
        o2.id = "opt_heavy";
        o2.role = pp::ObjectiveRole::Optional;
        o2.filter.minWeight = 2000.0f;
        o2.targetCount = 1u;
        o2.reward = 500;
        cfg.objectives.push_back(o2);

        pp::FieldMissionTracker tracker(cfg);
        tracker.advanceTime(12.5);
        tracker.recordTargetEvent(
            makeEvent(10u, "Utahraptor", pp::TargetSex::Male, 850.0f, pp::TargetOutcome::Defeated));
        tracker.advanceTime(7.5);
        tracker.recordTargetEvent(
            makeEvent(20u, "Triceratops", pp::TargetSex::Female, 4500.0f, pp::TargetOutcome::Sedated));
        tracker.recordTargetEvent(
            makeEvent(10u, "Utahraptor", pp::TargetSex::Male, 850.0f, pp::TargetOutcome::Defeated)); // dup
        tracker.advanceTime(5.0);
        tracker.recordTargetEvent(
            makeEvent(30u, "Utahraptor", pp::TargetSex::Female, 780.0f, pp::TargetOutcome::Defeated));
        return tracker.summary();
    };

    const pp::HuntSummary a = runScenario();
    const pp::HuntSummary b = runScenario();
    verifySummaryInvariants(a);
    FO_REQUIRE(a.status == pp::MissionStatus::Succeeded);
    FO_REQUIRE(a.status == b.status);
    FO_REQUIRE_NEAR(a.elapsedSeconds, 25.0, 1e-9);
    FO_REQUIRE_NEAR(a.remainingTimeSeconds, 275.0, 1e-9);
    FO_REQUIRE(a.elapsedSeconds == b.elapsedSeconds);
    FO_REQUIRE(a.earnedReward == 1500 && a.earnedReward == b.earnedReward);
    FO_REQUIRE(a.maxPossibleReward == 1500);
    FO_REQUIRE_NEAR(a.heaviestTargetWeight, 4500.0, 1e-5);
    FO_REQUIRE(a.speciesTallies.size() == 2u && b.speciesTallies.size() == 2u);
    // Deterministic alphabetical order: Triceratops before Utahraptor.
    FO_REQUIRE(a.speciesTallies[0].speciesTag == "Triceratops");
    FO_REQUIRE(a.speciesTallies[1].speciesTag == "Utahraptor");
    FO_REQUIRE(a.speciesTallies[1].defeatedCount == 2u);
    FO_REQUIRE(a.recordedTakes.size() == 3u && b.recordedTakes.size() == 3u);
    for (std::size_t i = 0u; i < a.recordedTakes.size(); ++i) {
        FO_REQUIRE(a.recordedTakes[i].actorId == b.recordedTakes[i].actorId);
        FO_REQUIRE(a.recordedTakes[i].speciesTag == b.recordedTakes[i].speciesTag);
        FO_REQUIRE(a.recordedTakes[i].timestampSeconds == b.recordedTakes[i].timestampSeconds);
        FO_REQUIRE(a.recordedTakes[i].creditedObjectiveIndices ==
                   b.recordedTakes[i].creditedObjectiveIndices);
    }
}

void testHuntAdapterAndShotTraceBridge() {
    const std::string syntheticMissionsSss =
        "object MissionBase\n"
        "{\n"
        "    set mapName \"cretaceous13\"\n"
        "    set timeOfDay 09:30\n"
        "}\n"
        "object Mission14:MissionBase\n"
        "{\n"
        "    set name \"Raptor & Alias Contract\"\n"
        "    set trigger1 \"Iguanadon 1200 male 0 2 3 10 0 0 0 14 1500\"\n"
        "    set trigger2 \"Utahraptor 2500 female 1 1 2 15 0 0 7 14 400\"\n"
        "}\n"
        "object MissionRandom:MissionBase\n"
        "{\n"
        "    set name \"Random Hunt\"\n"
        "    set random yes\n"
        "    set numNeed 2\n"
        "    set need1 \"Bag a Male Styracosaurus\"\n"
        "    set trigger11 \"Styracosaurus 800 male 0 1 4 0 0 0 0 99 0\"\n"
        "    set need2 \"Sedate a Gastonia\"\n"
        "    set trigger21 \"Gastonia 900 dontCare 1 1 1 0 0 0 0 99 0\"\n"
        "}\n";

    const pp::MissionScript script = pp::parseMissionScript(syntheticMissionsSss);

    // 1. Template object without triggers fails cleanly.
    const auto templateRes = pp::adaptHuntMissionByName(script, "MissionBase");
    FO_REQUIRE(!templateRes.ok && !templateRes.error.empty());

    // 2. Unknown mission fails cleanly.
    FO_REQUIRE(!pp::adaptHuntMissionByName(script, "Mission999").ok);

    // 3. Standard mission rejects spurious needIndex.
    pp::HuntMissionAdapterOptions badStdOpts{};
    badStdOpts.needIndex = 1;
    FO_REQUIRE(!pp::adaptHuntMissionByName(script, "Mission14", badStdOpts).ok);

    // 4. Standard mission adapts cleanly with alias normalization, minutes->seconds scaling,
    //    aliveFlag->SedatedOnly, weightReq->minWeight, and special!=0 warning.
    pp::HuntMissionAdapterOptions stdOpts{};
    stdOpts.timeLimitUnitSeconds = 60.0;
    const auto adapted = pp::adaptHuntMissionByName(script, "Mission14", stdOpts);
    FO_REQUIRE(adapted.ok);
    FO_REQUIRE(adapted.config.missionId == "Mission14");
    FO_REQUIRE(adapted.config.missionName == "Raptor & Alias Contract");
    FO_REQUIRE(adapted.config.mapName == "cretaceous13");
    FO_REQUIRE(adapted.config.objectives.size() == 2u);
    FO_REQUIRE(adapted.config.objectives[0].filter.speciesTag == "Iguanodon");
    FO_REQUIRE(adapted.config.objectives[0].filter.sex == pp::TargetSexReq::Male);
    FO_REQUIRE_NEAR(adapted.config.objectives[0].filter.minWeight, 1500.0, 1e-5);
    FO_REQUIRE(adapted.config.objectives[0].outcomeReq == pp::ObjectiveOutcomeReq::DefeatedOnly);
    FO_REQUIRE(adapted.config.objectives[0].targetCount == 2u);
    FO_REQUIRE_NEAR(adapted.config.objectives[0].timeLimitSeconds, 600.0, 1e-6);
    FO_REQUIRE(adapted.config.objectives[0].reward == 1200);

    FO_REQUIRE(adapted.config.objectives[1].filter.speciesTag == "Utahraptor");
    FO_REQUIRE(adapted.config.objectives[1].filter.sex == pp::TargetSexReq::Female);
    FO_REQUIRE(adapted.config.objectives[1].outcomeReq == pp::ObjectiveOutcomeReq::SedatedOnly);
    FO_REQUIRE(adapted.config.objectives[1].failOnWrongOutcome);
    FO_REQUIRE_NEAR(adapted.config.objectives[1].timeLimitSeconds, 900.0, 1e-6);
    FO_REQUIRE(adapted.warnings.size() == 1u);

    // Alias preservation when normalizeSpeciesAliases == false.
    pp::HuntMissionAdapterOptions rawOpts{};
    rawOpts.normalizeSpeciesAliases = false;
    const auto rawAdapted = pp::adaptHuntMissionByName(script, "Mission14", rawOpts);
    FO_REQUIRE(rawAdapted.ok);
    FO_REQUIRE(rawAdapted.config.objectives[0].filter.speciesTag == "Iguanadon");

    // End-to-end HuntDinosaurSpawn + ActorVitalStatus -> FieldMissionTracker completion!
    pp::FieldMissionTracker tracker(adapted.config);

    auto makeSpawn = [](std::string name, pp::DinosaurSpecies sp, pp::DinosaurSex sex, float weight) {
        pp::HuntDinosaurSpawn s{};
        s.actorName = std::move(name);
        s.species = sp;
        s.speciesName = std::string(pp::dinosaurSpeciesName(sp));
        s.sex = sex;
        s.interpolatedWeight = weight;
        return s;
    };

    const auto sp1 = makeSpawn("Dino-Iguanodon0", pp::DinosaurSpecies::Iguanodon, pp::DinosaurSex::Male, 1600.0f);
    const auto sp2 = makeSpawn("Dino-Iguanodon1", pp::DinosaurSpecies::Iguanodon, pp::DinosaurSex::Male, 1800.0f);
    const auto sp3 = makeSpawn("Dino-Utahraptor0", pp::DinosaurSpecies::Utahraptor, pp::DinosaurSex::Female, 520.0f);

    // Bridge shot_trace ActorVitalStatus -> TargetOutcome.
    FO_REQUIRE(!pp::targetOutcomeFromVitalStatus(pp::ActorVitalStatus::Awake).has_value());
    const auto lethalOutcome = pp::targetOutcomeFromVitalStatus(pp::ActorVitalStatus::Defeated);
    const auto sleepOutcome = pp::targetOutcomeFromVitalStatus(pp::ActorVitalStatus::Asleep);
    FO_REQUIRE(lethalOutcome.has_value() && *lethalOutcome == pp::TargetOutcome::Defeated);
    FO_REQUIRE(sleepOutcome.has_value() && *sleepOutcome == pp::TargetOutcome::Sedated);

    FO_REQUIRE(tracker.recordTargetEvent({pp::makeFieldTargetIdentity(sp1), *lethalOutcome, std::nullopt})
                   .creditedObjectiveIndices.size() == 1u);
    FO_REQUIRE(tracker.recordTargetEvent({pp::makeFieldTargetIdentity(sp2), *lethalOutcome, std::nullopt})
                   .creditedObjectiveIndices.size() == 1u);
    FO_REQUIRE(tracker.status() == pp::MissionStatus::Active);

    const auto winRes =
        tracker.recordTargetEvent({pp::makeFieldTargetIdentity(sp3), *sleepOutcome, std::nullopt});
    FO_REQUIRE(winRes.creditedObjectiveIndices.size() == 1u && winRes.creditedObjectiveIndices[0] == 1u);
    FO_REQUIRE(tracker.status() == pp::MissionStatus::Succeeded);
    FO_REQUIRE(tracker.summary().earnedReward == 3700);

    // 5. Random / need-group mission requires explicit valid needIndex (1..numNeed).
    FO_REQUIRE(!pp::adaptHuntMissionByName(script, "MissionRandom").ok);
    pp::HuntMissionAdapterOptions badIdx{};
    badIdx.needIndex = 0;
    FO_REQUIRE(!pp::adaptHuntMissionByName(script, "MissionRandom", badIdx).ok);
    badIdx.needIndex = 3;
    FO_REQUIRE(!pp::adaptHuntMissionByName(script, "MissionRandom", badIdx).ok);

    pp::HuntMissionAdapterOptions need2Opts{};
    need2Opts.needIndex = 2;
    const auto need2 = pp::adaptHuntMissionByName(script, "MissionRandom", need2Opts);
    FO_REQUIRE(need2.ok);
    FO_REQUIRE(need2.config.objectives.size() == 1u);
    FO_REQUIRE(need2.config.objectives[0].label == "Sedate a Gastonia");
    FO_REQUIRE(need2.config.objectives[0].filter.speciesTag == "Gastonia");
    FO_REQUIRE(need2.config.objectives[0].filter.sex == pp::TargetSexReq::Any);
    FO_REQUIRE(need2.config.objectives[0].outcomeReq == pp::ObjectiveOutcomeReq::SedatedOnly);

    // 6. Stock Missions.sss aliveFlag==2 (dead/trophy), special=1 (egg), special=4 (pay-by-pound),
    //    and species weight/bitmask table (lines 8-9, 19-29).
    const std::string specialMissionsSss =
        "object MissionBase\n"
        "{\n"
        "    set mapname \"cretaceous13\"\n"
        "}\n"
        "object MissionCorpse:MissionBase\n"
        "{\n"
        "    set name \"Corpse Contract\"\n"
        "    set trigger1 \"Utahraptor 1000 dontCare 2 1 133 0 0 0 0 1 0\"\n"
        "}\n"
        "object MissionEgg:MissionBase\n"
        "{\n"
        "    set name \"Egg Contract\"\n"
        "    set trigger1 \"Styracosaurus 75 dontCare 2 1 23 0 0 0 1 2 0\"\n"
        "}\n"
        "object MissionPound:MissionBase\n"
        "{\n"
        "    set name \"Pound Contract\"\n"
        "    set trigger1 \"TRex 500 male 2 1 256 0 0 0 4 3 0\"\n"
        "}\n";
    const pp::MissionScript specialScript = pp::parseMissionScript(specialMissionsSss);

    const auto corpseRes = pp::adaptHuntMissionByName(specialScript, "MissionCorpse");
    FO_REQUIRE(corpseRes.ok);
    FO_REQUIRE(corpseRes.config.objectives.size() == 1u);
    FO_REQUIRE(corpseRes.config.objectives[0].outcomeReq == pp::ObjectiveOutcomeReq::DefeatedOnly);
    FO_REQUIRE(!corpseRes.config.objectives[0].failOnWrongOutcome);
    FO_REQUIRE(corpseRes.warnings.empty());

    const auto eggRes = pp::adaptHuntMissionByName(specialScript, "MissionEgg");
    FO_REQUIRE(eggRes.ok);
    FO_REQUIRE(eggRes.config.objectives.size() == 1u);
    FO_REQUIRE(eggRes.config.objectives[0].filter.groupTag == "egg");
    FO_REQUIRE(eggRes.config.objectives[0].outcomeReq == pp::ObjectiveOutcomeReq::DefeatedOnly);
    FO_REQUIRE(eggRes.warnings.empty());

    const auto poundRes = pp::adaptHuntMissionByName(specialScript, "MissionPound");
    FO_REQUIRE(poundRes.ok);
    FO_REQUIRE(poundRes.warnings.empty());

    FO_REQUIRE(pp::missionSpecialKindFromFlag(0) == pp::MissionSpecialKind::None);
    FO_REQUIRE(pp::missionSpecialKindFromFlag(1) == pp::MissionSpecialKind::EggMission);
    FO_REQUIRE(pp::missionSpecialKindFromFlag(4) == pp::MissionSpecialKind::PayByPound);
    FO_REQUIRE(pp::missionSpecialKindFromFlag(7) == pp::MissionSpecialKind::None);

    const auto* gasW = pp::findMissionSpeciesWeightRange(pp::DinosaurSpecies::Gastonia);
    FO_REQUIRE(gasW != nullptr && gasW->otherDinosBit == 1u &&
               gasW->femaleMinLbs == 3500 && gasW->femaleMaxLbs == 4500 &&
               gasW->maleMinLbs == 3500 && gasW->maleMaxLbs == 4500);
    const auto* styW = pp::findMissionSpeciesWeightRange(pp::DinosaurSpecies::Styracosaurus);
    FO_REQUIRE(styW != nullptr && styW->otherDinosBit == 4u &&
               styW->femaleMinLbs == 5500 && styW->femaleMaxLbs == 6500 &&
               styW->maleMinLbs == 4500 && styW->maleMaxLbs == 5500);
    const auto* rexW = pp::findMissionSpeciesWeightRange(pp::DinosaurSpecies::TRex);
    FO_REQUIRE(rexW != nullptr && rexW->otherDinosBit == 256u &&
               rexW->femaleMinLbs == 9000 && rexW->femaleMaxLbs == 11000 &&
               rexW->maleMinLbs == 13000 && rexW->maleMaxLbs == 15000);
    FO_REQUIRE(pp::findMissionSpeciesWeightRange(pp::DinosaurSpecies::Unknown) == nullptr);

    // 7. Stock Missions.sss open-ended (quantity == 0) missions (Mission15, Mission33, Mission36,
    //    Mission43, Mission46): stay Active across multiple takes, pay count * reward on extraction,
    //    respect timer expiry, and can be rejected with allowOpenEndedTriggers == false.
    const std::string openEndedSss =
        "object MissionBase\n"
        "{\n"
        "    set mapname \"cretaceous13.zon\"\n"
        "}\n"
        "object Mission15:MissionBase\n"
        "{\n"
        "    set name \"Styracosaurus Eggs\"\n"
        "    set trigger1 \"Styracosaurus 75 dontCare 2 0 23 0 0 0 1 2 0\"\n"
        "}\n"
        "object Mission36:MissionBase\n"
        "{\n"
        "    set name \"Triceratops Multikill\"\n"
        "    set trigger1 \"Triceratops 2000 dontCare 2 0 276 600 0 0 0 1 0\"\n"
        "}\n"
        "object Mission46:MissionBase\n"
        "{\n"
        "    set name \"T-Rex Theory\"\n"
        "    set trigger1 \"TRex 3000 dontCare 2 0 290 0 0 0 0 3 0\"\n"
        "}\n";
    const pp::MissionScript openScript = pp::parseMissionScript(openEndedSss);

    pp::HuntMissionAdapterOptions forbidOpenOpts{};
    forbidOpenOpts.allowOpenEndedTriggers = false;
    FO_REQUIRE(!pp::adaptHuntMissionByName(openScript, "Mission36", forbidOpenOpts).ok);

    const auto m15Res = pp::adaptHuntMissionByName(openScript, "Mission15");
    FO_REQUIRE(m15Res.ok);
    FO_REQUIRE(!m15Res.config.autoCompleteOnRequiredMet);
    FO_REQUIRE(m15Res.config.objectives.size() == 1u);
    FO_REQUIRE(m15Res.config.objectives[0].openEnded);
    FO_REQUIRE(m15Res.config.objectives[0].targetCount == 0u);
    FO_REQUIRE(m15Res.config.objectives[0].filter.groupTag == "egg");
    FO_REQUIRE(m15Res.warnings.empty());

    const auto m36Res = pp::adaptHuntMissionByName(openScript, "Mission36");
    FO_REQUIRE(m36Res.ok);
    FO_REQUIRE(!m36Res.config.autoCompleteOnRequiredMet);
    FO_REQUIRE(m36Res.config.objectives[0].openEnded);
    FO_REQUIRE_NEAR(m36Res.config.objectives[0].timeLimitSeconds, 600.0, 1e-6);

    pp::FieldMissionTracker m36Tracker(m36Res.config);
    FO_REQUIRE(m36Tracker.isValid());
    FO_REQUIRE(!m36Tracker.allRequiredCompleted());
    FO_REQUIRE(!m36Tracker.completeExtraction(false));
    FO_REQUIRE(m36Tracker.recordTargetEvent(
                   makeEvent(101u, "Triceratops", pp::TargetSex::Male, 10000.0f, pp::TargetOutcome::Defeated))
                   .creditedObjectiveIndices.size() == 1u);
    FO_REQUIRE(m36Tracker.status() == pp::MissionStatus::Active);
    FO_REQUIRE(m36Tracker.allRequiredCompleted());
    FO_REQUIRE(m36Tracker.recordTargetEvent(
                   makeEvent(102u, "Triceratops", pp::TargetSex::Female, 12000.0f, pp::TargetOutcome::Defeated))
                   .creditedObjectiveIndices.size() == 1u);
    FO_REQUIRE(m36Tracker.recordTargetEvent(
                   makeEvent(103u, "Triceratops", pp::TargetSex::Male, 9800.0f, pp::TargetOutcome::Defeated))
                   .creditedObjectiveIndices.size() == 1u);
    FO_REQUIRE(m36Tracker.status() == pp::MissionStatus::Active);
    FO_REQUIRE(m36Tracker.completeExtraction());
    FO_REQUIRE(m36Tracker.status() == pp::MissionStatus::Succeeded);
    const pp::HuntSummary m36Sum = m36Tracker.summary();
    verifySummaryInvariants(m36Sum);
    FO_REQUIRE(m36Sum.objectives[0].openEnded);
    FO_REQUIRE(m36Sum.objectives[0].currentCount == 3u);
    FO_REQUIRE(m36Sum.earnedReward == 6000);
    FO_REQUIRE(m36Sum.maxPossibleReward == 0);

    // Prohibited + openEnded must be rejected.
    pp::FieldMissionConfig badOpenCfg{};
    badOpenCfg.autoCompleteOnRequiredMet = false;
    pp::FieldObjectiveSpec badOpenObj{};
    badOpenObj.id = "bad_open";
    badOpenObj.role = pp::ObjectiveRole::Prohibited;
    badOpenObj.openEnded = true;
    badOpenObj.targetCount = 0u;
    badOpenCfg.objectives.push_back(badOpenObj);
    FO_REQUIRE(!pp::validateMissionConfig(badOpenCfg).valid);

    // Open-ended Mission46 adapts cleanly without timer.
    const auto m46Res = pp::adaptHuntMissionByName(openScript, "Mission46");
    FO_REQUIRE(m46Res.ok);
    FO_REQUIRE(m46Res.config.objectives[0].openEnded);
    FO_REQUIRE_NEAR(m46Res.config.objectives[0].timeLimitSeconds, 0.0, 1e-6);

    // Stock Missions.sss aliveFlag == 0 (e.g. Mission43) uses eitherTriggerOutcome.
    const std::string m43Sss =
        "object MissionBase\n"
        "{\n"
        "    set mapname \"cretaceous24.zon\"\n"
        "}\n"
        "object Mission43:MissionBase\n"
        "{\n"
        "    set name \"Lambeosaurus Multikill\"\n"
        "    set trigger1 \"Lambeosaurus 1200 dontCare 0 0 37 600 0 0 0 2 0\"\n"
        "}\n";
    const pp::MissionScript m43Script = pp::parseMissionScript(m43Sss);
    const auto m43Default = pp::adaptHuntMissionByName(m43Script, "Mission43");
    FO_REQUIRE(m43Default.ok);
    FO_REQUIRE(m43Default.config.objectives[0].outcomeReq == pp::ObjectiveOutcomeReq::DefeatedOnly);

    pp::HuntMissionAdapterOptions anyEitherOpts{};
    anyEitherOpts.eitherTriggerOutcome = pp::ObjectiveOutcomeReq::Any;
    const auto m43Any = pp::adaptHuntMissionByName(m43Script, "Mission43", anyEitherOpts);
    FO_REQUIRE(m43Any.ok);
    FO_REQUIRE(m43Any.config.objectives[0].outcomeReq == pp::ObjectiveOutcomeReq::Any);
    FO_REQUIRE(!m43Any.config.objectives[0].failOnWrongOutcome);
    pp::FieldMissionTracker m43Tracker(m43Any.config);
    FO_REQUIRE(m43Tracker.recordTargetEvent(
                   makeEvent(201u, "Lambeosaurus", pp::TargetSex::Male, 16000.0f, pp::TargetOutcome::Sedated))
                   .creditedObjectiveIndices.size() == 1u);
    FO_REQUIRE(m43Tracker.recordTargetEvent(
                   makeEvent(202u, "Lambeosaurus", pp::TargetSex::Female, 16000.0f, pp::TargetOutcome::Defeated))
                   .creditedObjectiveIndices.size() == 1u);
    FO_REQUIRE(m43Tracker.summary().objectives[0].currentCount == 2u);
    FO_REQUIRE(m43Tracker.summary().earnedReward == 2400);
}

void testValidationAndFailClosed() {
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const double dnan = std::numeric_limits<double>::quiet_NaN();
    const double dinf = std::numeric_limits<double>::infinity();

    // Empty objectives -> invalid.
    {
        pp::FieldMissionConfig empty{};
        FO_REQUIRE(!pp::validateMissionConfig(empty).valid);
        pp::FieldMissionTracker t(empty);
        FO_REQUIRE(!t.isValid());
        FO_REQUIRE(t.status() == pp::MissionStatus::Failed);
        FO_REQUIRE(t.failureReason() == pp::MissionFailureReason::InvalidMission);
        FO_REQUIRE(t.recordTargetEvent(
                       makeEvent(1u, "TRex", pp::TargetSex::Male, 1000.0f, pp::TargetOutcome::Defeated))
                       .disposition == pp::TargetEventDisposition::MissionAlreadyEnded);
    }

    // autoCompleteOnRequiredMet == true with 0 Required objectives -> invalid;
    // setting autoCompleteOnRequiredMet == false makes optional-only mission valid!
    {
        pp::FieldMissionConfig optOnly{};
        pp::FieldObjectiveSpec opt{};
        opt.id = "bonus";
        opt.role = pp::ObjectiveRole::Optional;
        opt.targetCount = 1u;
        optOnly.objectives.push_back(opt);

        FO_REQUIRE(!pp::validateMissionConfig(optOnly).valid);
        optOnly.autoCompleteOnRequiredMet = false;
        FO_REQUIRE(pp::validateMissionConfig(optOnly).valid);

        pp::FieldMissionTracker t(optOnly);
        FO_REQUIRE(t.isValid() && t.status() == pp::MissionStatus::Active);
        FO_REQUIRE(t.completeExtraction());
        FO_REQUIRE(t.status() == pp::MissionStatus::Succeeded);
    }

    // Invalid numeric / enum / duplicate-id configs.
    {
        pp::FieldMissionConfig cfg{};
        pp::FieldObjectiveSpec obj{};
        obj.id = "dup";
        obj.targetCount = 0u;
        cfg.objectives.push_back(obj);
        FO_REQUIRE(!pp::validateMissionConfig(cfg).valid);

        cfg.objectives[0].targetCount = 1u;
        cfg.objectives[0].filter.minWeight = 500.0f;
        cfg.objectives[0].filter.maxWeight = 400.0f;
        FO_REQUIRE(!pp::validateMissionConfig(cfg).valid);

        cfg.objectives[0].filter.maxWeight = qnan;
        FO_REQUIRE(!pp::validateMissionConfig(cfg).valid);

        cfg.objectives[0].filter.maxWeight = 600.0f;
        cfg.missionTimeLimitSeconds = -5.0;
        FO_REQUIRE(!pp::validateMissionConfig(cfg).valid);

        cfg.missionTimeLimitSeconds = dnan;
        FO_REQUIRE(!pp::validateMissionConfig(cfg).valid);

        cfg.missionTimeLimitSeconds = 0.0;
        cfg.objectives.push_back(cfg.objectives[0]); // Duplicate id "dup"
        FO_REQUIRE(!pp::validateMissionConfig(cfg).valid);
    }

    // Invalid runtime events and invalid advanceTime fail closed without corrupting state.
    {
        pp::FieldMissionConfig cfg{};
        pp::FieldObjectiveSpec obj{};
        obj.id = "req1";
        obj.filter.speciesTag = "Gastonia";
        obj.targetCount = 1u;
        cfg.objectives.push_back(obj);

        pp::FieldMissionTracker tracker(cfg);

        // Missing both actorId and actorKey.
        pp::FieldTargetEvent noId{};
        noId.target.speciesTag = "Gastonia";
        FO_REQUIRE(tracker.recordTargetEvent(noId).disposition == pp::TargetEventDisposition::InvalidEvent);

        // Whitespace-only actorKey.
        noId.target.actorKey = "   ";
        FO_REQUIRE(tracker.recordTargetEvent(noId).disposition == pp::TargetEventDisposition::InvalidEvent);

        // Negative or NaN weight.
        FO_REQUIRE(tracker.recordTargetEvent(
                       makeEvent(1u, "Gastonia", pp::TargetSex::Male, -10.0f, pp::TargetOutcome::Defeated))
                       .disposition == pp::TargetEventDisposition::InvalidEvent);
        FO_REQUIRE(tracker.recordTargetEvent(
                       makeEvent(2u, "Gastonia", pp::TargetSex::Male, qnan, pp::TargetOutcome::Defeated))
                       .disposition == pp::TargetEventDisposition::InvalidEvent);

        // Invalid timestamp and invalid enum casts.
        pp::FieldTargetEvent badTs =
            makeEvent(3u, "Gastonia", pp::TargetSex::Male, 500.0f, pp::TargetOutcome::Defeated);
        badTs.timestampSeconds = -1.0;
        FO_REQUIRE(tracker.recordTargetEvent(badTs).disposition == pp::TargetEventDisposition::InvalidEvent);

        pp::FieldTargetEvent badEnum =
            makeEvent(4u, "Gastonia", pp::TargetSex::Male, 500.0f, static_cast<pp::TargetOutcome>(99));
        FO_REQUIRE(tracker.recordTargetEvent(badEnum).disposition == pp::TargetEventDisposition::InvalidEvent);

        // Invalid dt values.
        FO_REQUIRE(!tracker.advanceTime(0.0));
        FO_REQUIRE(!tracker.advanceTime(-3.0));
        FO_REQUIRE(!tracker.advanceTime(dnan));
        FO_REQUIRE(!tracker.advanceTime(dinf));
        FO_REQUIRE_NEAR(tracker.elapsedSeconds(), 0.0, 1e-9);

        const pp::HuntSummary sum = tracker.summary();
        verifySummaryInvariants(sum);
        FO_REQUIRE(sum.invalidEventsIgnored == 6u);
        FO_REQUIRE(sum.acceptedEvents == 0u);
        FO_REQUIRE(tracker.status() == pp::MissionStatus::Active);
    }
}

void testWinWeightAndWinTimePropagation() {
    // 1. validateMissionConfig rejects negative winWeightLbs / winTimeSeconds.
    {
        pp::FieldMissionConfig cfg{};
        pp::FieldObjectiveSpec obj{};
        obj.id = "req1";
        obj.filter.speciesTag = "Gastonia";
        obj.targetCount = 1u;
        cfg.objectives.push_back(obj);

        cfg.winWeightLbs = -1;
        FO_REQUIRE(!pp::validateMissionConfig(cfg).valid);
        cfg.winWeightLbs = 0;

        cfg.winTimeSeconds = -1;
        FO_REQUIRE(!pp::validateMissionConfig(cfg).valid);
        cfg.winTimeSeconds = 0;
        FO_REQUIRE(pp::validateMissionConfig(cfg).valid);
    }

    // 2. adaptHuntMissionSpec propagates Missions.sss winweight/wintime and 1s trigger timeLimit.
    {
        pp::MissionSpec spec{};
        spec.objectName = "Mission45";
        spec.displayName = "T-Rex Capture";
        spec.mapName = "cretaceous24.zon";
        spec.winWeightLbs = 10750;
        spec.winTimeSeconds = 300;
        pp::MissionTrigger trig{};
        trig.key = "trigger1";
        trig.targetSpeciesRaw = "TRex";
        trig.targetSpecies = pp::DinosaurSpecies::TRex;
        trig.pay = 4500;
        trig.gender = pp::MissionGenderReq::Female;
        trig.aliveFlag = 1;
        trig.quantity = 1;
        trig.timeLimit = 540; // Missions.sss: "nine minutes of portal time" -> 540s
        spec.triggers.push_back(trig);

        const auto adapted = pp::adaptHuntMissionSpec(spec);
        FO_REQUIRE(adapted.ok);
        FO_REQUIRE(adapted.config.winWeightLbs == 10750);
        FO_REQUIRE(adapted.config.winTimeSeconds == 300);
        FO_REQUIRE(adapted.config.objectives.size() == 1u);
        FO_REQUIRE_NEAR(adapted.config.objectives[0].timeLimitSeconds, 540.0, 1e-9);

        // Before completion: metWinTime is false even while elapsed <= winTimeSeconds.
        pp::FieldMissionTracker tracker(adapted.config);
        FO_REQUIRE(!tracker.advanceTime(120.0));
        auto s0 = tracker.summary();
        FO_REQUIRE(s0.winWeightLbs == 10750);
        FO_REQUIRE(s0.winTimeSeconds == 300);
        FO_REQUIRE_NEAR(s0.totalWeightTaken, 0.0, 1e-6);
        FO_REQUIRE(!s0.metWinWeight);
        FO_REQUIRE(!s0.metWinTime);

        // Completing within 300s with weight >= 10750 lbs sets both advisory flags true.
        auto r1 = tracker.recordTargetEvent(
            makeEvent(1u, "TRex", pp::TargetSex::Female, 10800.0f, pp::TargetOutcome::Sedated));
        FO_REQUIRE(r1.missionStatus == pp::MissionStatus::Succeeded);
        auto s1 = tracker.summary();
        verifySummaryInvariants(s1);
        FO_REQUIRE_NEAR(s1.totalWeightTaken, 10800.0, 1e-3);
        FO_REQUIRE(s1.metWinWeight);
        FO_REQUIRE(s1.metWinTime);
    }

    // 3. Completing over winTimeSeconds or under winWeightLbs leaves the corresponding flag false.
    {
        pp::FieldMissionConfig cfg{};
        cfg.missionId = "par_miss";
        cfg.winWeightLbs = 5000;
        cfg.winTimeSeconds = 200;
        pp::FieldObjectiveSpec obj{};
        obj.id = "req1";
        obj.filter.speciesTag = "Gastonia";
        obj.targetCount = 1u;
        cfg.objectives.push_back(obj);

        pp::FieldMissionTracker tracker(cfg);
        FO_REQUIRE(!tracker.advanceTime(201.0));
        auto r = tracker.recordTargetEvent(
            makeEvent(1u, "Gastonia", pp::TargetSex::Male, 4200.0f, pp::TargetOutcome::Defeated));
        FO_REQUIRE(r.missionStatus == pp::MissionStatus::Succeeded);
        auto s = tracker.summary();
        verifySummaryInvariants(s);
        FO_REQUIRE_NEAR(s.totalWeightTaken, 4200.0, 1e-3);
        FO_REQUIRE(!s.metWinWeight);
        FO_REQUIRE(!s.metWinTime);
    }
}

void testOriginalMissionScoringHelpers() {
    FO_REQUIRE(pp::kMaxStarMissionIndex == 6);

    // formatMissionPayString (0x004AC681..0x004AC752)
    FO_REQUIRE(pp::formatMissionPayString(500, 1, false) == "500 each");
    FO_REQUIRE(pp::formatMissionPayString(1200, 4, false) == "1200 / ton");
    FO_REQUIRE(pp::formatMissionPayString(750, 0, true) == "750 each");
    FO_REQUIRE(pp::formatMissionPayString(3000, 0, false) == "3000");

    // computeRescueCreditCost (0x00420A9D..0x00420AEB & 0x00433FA5..0x00433FF3)
    FO_REQUIRE(pp::computeRescueCreditCost(0, 3) == 3000);
    FO_REQUIRE(pp::computeRescueCreditCost(5000, 2) == 2500);
    FO_REQUIRE(pp::computeRescueCreditCost(5001, 2) == 2500);

    // evaluateMissionStars (0x0048F34D..0x0048F43A)
    const auto exact = pp::evaluateMissionStars(10000, 10000, 300, 300);
    FO_REQUIRE(exact.weightStar);
    FO_REQUIRE(exact.timeStar);

    const auto miss = pp::evaluateMissionStars(9999, 10000, 301, 300);
    FO_REQUIRE(!miss.weightStar);
    FO_REQUIRE(!miss.timeStar);

    const auto sentinel = pp::evaluateMissionStars(12000, 10000, -1, 300);
    FO_REQUIRE(sentinel.weightStar);
    FO_REQUIRE(!sentinel.timeStar);

    // HuntSummary integration: payDisplay, rescueCostCredits, starsEligible, fractional star rounding
    {
        pp::FieldMissionConfig cfg{};
        cfg.missionId = "recap_star";
        cfg.episodeNumber = 2;
        cfg.missionIndex = pp::kMaxStarMissionIndex;
        cfg.specialKind = static_cast<std::int32_t>(pp::MissionSpecialKind::PayByPound);
        cfg.missionPay = 1200;
        cfg.winWeightLbs = 10000;
        cfg.winTimeSeconds = 200;

        pp::FieldObjectiveSpec obj{};
        obj.id = "req1";
        obj.filter.speciesTag = "TRex";
        obj.targetCount = 1u;
        cfg.objectives.push_back(obj);

        pp::FieldMissionTracker tracker(cfg);
        FO_REQUIRE(!tracker.advanceTime(200.1));
        const auto sActive = tracker.summary();
        FO_REQUIRE(sActive.payDisplay == "1200 / ton");
        FO_REQUIRE(sActive.rescueCostCredits == 600);
        FO_REQUIRE(sActive.starsEligible);
        FO_REQUIRE(!sActive.metWinWeight);
        FO_REQUIRE(!sActive.metWinTime);

        const auto r = tracker.recordTargetEvent(
            makeEvent(1u, "TRex", pp::TargetSex::Female, 9999.9f, pp::TargetOutcome::Defeated));
        FO_REQUIRE(r.missionStatus == pp::MissionStatus::Succeeded);
        const auto sDone = tracker.summary();
        verifySummaryInvariants(sDone);
        FO_REQUIRE(!sDone.metWinWeight); // floor(9999.9) == 9999 < 10000
        FO_REQUIRE(!sDone.metWinTime);   // ceil(200.1) == 201 > 200
    }

    // missionIndex > kMaxStarMissionIndex -> starsEligible == false; missionPay == 0 -> episode*1000
    {
        pp::FieldMissionConfig cfg{};
        cfg.missionId = "recap_bonus";
        cfg.episodeNumber = 3;
        cfg.missionIndex = pp::kMaxStarMissionIndex + 1;
        cfg.missionPay = 0;
        cfg.perTakePayFlag = true;
        pp::FieldObjectiveSpec obj{};
        obj.id = "req1";
        obj.filter.speciesTag = "TRex";
        obj.targetCount = 1u;
        cfg.objectives.push_back(obj);

        pp::FieldMissionTracker tracker(cfg);
        const auto s = tracker.summary();
        FO_REQUIRE(!s.starsEligible);
        FO_REQUIRE(s.rescueCostCredits == 3000);
        FO_REQUIRE(s.payDisplay == "0 each");
    }

    // adaptHuntMissionSpec single-trigger propagation into HuntSummary
    {
        pp::MissionSpec spec{};
        spec.objectName = "Mission15";
        spec.mapName = "cretaceous13.zon";
        pp::MissionTrigger trig{};
        trig.key = "trigger1";
        trig.targetSpeciesRaw = "Raptor";
        trig.pay = 500;
        trig.special = static_cast<std::int32_t>(pp::MissionSpecialKind::EggMission);
        trig.quantity = 0;
        spec.triggers.push_back(trig);

        const auto adapted = pp::adaptHuntMissionSpec(spec);
        FO_REQUIRE(adapted.ok);
        FO_REQUIRE(adapted.config.specialKind == 1);
        FO_REQUIRE(adapted.config.missionPay == 500);
        FO_REQUIRE(adapted.config.perTakePayFlag);
        pp::FieldMissionTracker tracker(adapted.config);
        const auto s = tracker.summary();
        FO_REQUIRE(s.payDisplay == "500 each");
        FO_REQUIRE(s.rescueCostCredits == 250);
    }
}

} // namespace

int main() {
    try {
        testIdentityFilteringAndProgress();
        testDeduplicationAndEscalation();
        testFailureModesAndTimers();
        testHuntSummaryAndDeterminism();
        testHuntAdapterAndShotTraceBridge();
        testValidationAndFailClosed();
        testWinWeightAndWinTimePropagation();
        testOriginalMissionScoringHelpers();
        std::cout << "field_objectives_tests: all synthetic checks passed\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "field_objectives_tests failed: " << ex.what() << "\n";
        return 1;
    }
}
