#include "../src/TrackingMath.h"
#include <cassert>

int main()
{
    using namespace Tracking;
    const Settings defaults;

    auto iniTurn = defaults.turn;
    iniTurn.speed = 90.0F * radiansPerDegree;
    const auto speedAt = [&](float localTime) {
        ClipRules rules;
        assert(rules.Add("NPCAttackTrackingSpeed 180", 0.50F, localTime));
        assert(rules.Add("NPCAttackTrackingSpeed 0", 0.70F, localTime));
        assert(rules.Add("NPCAttackTrackingSpeed 120", 0.20F, localTime));
        assert(!rules.Add("NPCAttackTrackingSpeed 361", 0.40F, localTime));
        return rules.ResolveTurn(iniTurn).speed;
    };
    assert(speedAt(0.0F) == 120.0F * radiansPerDegree);
    assert(speedAt(0.19F) == 120.0F * radiansPerDegree);
    assert(speedAt(0.20F) == 120.0F * radiansPerDegree);
    assert(speedAt(0.49F) == 120.0F * radiansPerDegree);
    assert(speedAt(0.50F) == 180.0F * radiansPerDegree);
    assert(speedAt(0.69F) == 180.0F * radiansPerDegree);
    assert(speedAt(0.70F) == 0.0F);

    ClipRules noValidSpeed;
    assert(!noValidSpeed.Add("NPCAttackTrackingSpeed 361", 0.10F, 0.20F));
    assert(noValidSpeed.ResolveTurn(iniTurn).speed == iniTurn.speed);

    ClipRules atEnd;
    assert(atEnd.Add("NPCAttackTracking timed 0.20", 0.15F, 0.15F + 0.20F));
    assert(!atEnd.active);

    ClipRules skipped;
    assert(skipped.Add("NPCAttackTracking 60 -30 timed 0.02", 0.12F, 0.15F, 0.11F));
    const auto missed = skipped.ResolveTimed(-1.0F, defaults.sector);
    assert(missed && !missed->continuous);
    assert(std::abs(missed->endTime - 0.14F) < 0.00001F);
    assert(std::abs(missed->sector.right - 60.0F * radiansPerDegree) < 0.00001F);

    ClipRules lateStart;
    assert(lateStart.Add("NPCAttackTracking timed 0.02", 0.12F, 0.15F));
    assert(!lateStart.ResolveTimed(-1.0F, defaults.sector));

    ClipRules observedBeforeEnd;
    assert(observedBeforeEnd.Add("NPCAttackTracking timed 0.02", 0.12F, 0.15F, 0.13F));
    assert(!observedBeforeEnd.ResolveTimed(-1.0F, defaults.sector));

    TurnPlan turn;
    const TurnPolicy duration{ TurnEnd::Duration, 0.02F, defaults.turn.speed };
    turn.Advance(true, false, 0.5F, defaults.sector, 0.15F, 0.14F);
    assert(std::abs(turn.TurnDelta(0.15F, 0.04F, duration) - 0.01F) < 0.00001F);
    assert(turn.TurnDelta(0.17F, 0.02F, duration) == 0.0F);

    const TurnPolicy shortTurn{ TurnEnd::Duration, 0.05F, defaults.turn.speed };
    turn.Advance(true, false, 0.5F, defaults.sector, 0.0F, 0.0F);
    float used = turn.TakeTurnDelta(0.0F, 0.04F, shortTurn);
    used += turn.TakeTurnDelta(0.01F, 0.01F, shortTurn);
    used += turn.TakeTurnDelta(0.03F, 0.02F, shortTurn);
    assert(std::abs(used - shortTurn.seconds) < 0.00001F);
    turn.Advance(true, false, -0.5F, defaults.sector, 0.06F, 0.06F);
    assert(turn.TakeTurnDelta(0.06F, 0.02F, shortTurn) == 0.02F);
    turn.Advance(true, true, 0.5F, defaults.sector, 0.10F, 0.10F);
    assert(turn.TakeTurnDelta(0.10F, 0.04F, shortTurn) == 0.04F);
    turn.Advance(false, false, std::nullopt, defaults.sector, 0.14F, 0.14F);
    assert(turn.TakeTurnDelta(0.14F, 0.04F, shortTurn) == 0.04F);

    ClipRules mixed;
    assert(mixed.Add("NPCAttackTracking 60 -30 timed 0.20", 0.15F, 0.24F, 0.20F));
    assert(mixed.Add("NPCAttackTracking 35 -70", 0.22F, 0.24F, 0.20F));
    const auto point = mixed.ResolveTimed(-1.0F, defaults.sector);
    assert(point && point->continuous && point->pointTime == 0.22F);
    assert(std::abs(point->sector.left + 70.0F * radiansPerDegree) < 0.00001F);
    const auto followingFrame = mixed.ResolveTimed(0.22F, defaults.sector);
    assert(followingFrame && followingFrame->continuous && !followingFrame->pointTime);
    assert(std::abs(followingFrame->sector.left + 30.0F * radiansPerDegree) < 0.00001F);

    ClipRules overlap;
    assert(overlap.Add("NPCAttackTracking 45 -45 timed 0.08", 0.12F, 0.16F, 0.11F));
    assert(overlap.Add("NPCAttackTracking 20 -20 timed 0.09", 0.14F, 0.16F, 0.11F));
    const auto latest = overlap.ResolveTimed(-1.0F, defaults.sector);
    assert(latest && latest->continuous);
    assert(std::abs(latest->sector.right - 20.0F * radiansPerDegree) < 0.00001F);

    // The frame at 0.022 game seconds in the BFCO reproduction sets atEnd
    // with local time still at zero. The following update resumes playback.
    bool ended = false;
    bool sampled = false;
    unsigned samples = 0;
    for (unsigned frame = 0; frame < 14; ++frame) {
        const float elapsed = frame * 0.022F;
        const float localTime = frame > 1 ? (frame - 1) * 0.022F : 0.0F;
        ended |= IsAttackClipEnd(frame == 1, true, localTime, 0.0F, 2.5F);
        const bool sample = !ended && ShouldSampleOpening(sampled, elapsed, defaults.openingDetectionSeconds);
        sampled |= sample;
        samples += sample;
    }
    assert(samples == 10);
    assert(IsAttackClipEnd(true, true, 2.5F, 0.0F, 2.5F));
    assert(IsAttackClipEnd(true, false, 0.0F, 0.0F, 2.5F));
    assert(!IsAttackClipEnd(true, true, 0.3F, 0.3F, 2.5F));

    // A live incoming BFCO swing should outrank an older clip during blending,
    // including the startup frame that falsely reports atEnd.
    assert(PreferAttackClip(IsAttackClipEnd(true, true, 0.0F, 0.0F, 2.5F),
        0.0F, false, false, 0.8F, true));
    assert(!PreferAttackClip(IsAttackClipEnd(true, true, 2.5F, 0.0F, 2.5F),
        0.0F, false, false, 0.8F, true));

    const double lastSeen = 12.0;
    assert(!AttackWindowExpired(lastSeen + 0.02, lastSeen));
    assert(!AttackWindowExpired(lastSeen + 30.0, lastSeen));
    assert(AttackWindowExpired(lastSeen + 30.02, lastSeen));

    // A new native draw can select a clip first observed partway into playback.
    assert(IsFadingAttackClip(0.25F, 0.08F, 0.02F, false));
    assert(!IsFadingAttackClip(0.25F, 0.08F, 0.02F, true));
    assert(!IsFadingAttackClip(0.14F, 0.08F, 0.06F, false));

    // Two intermediate updates could not read the attack graph. Interpolate
    // over the full interval between the previous and current observations.
    assert(std::abs(GameTimeAtClipBoundary(0.16F, 0.10F, 0.22F, 0.10F, 0.14F) -
        0.12F) < 0.00001F);
    assert(GameTimeAtClipBoundary(0.16F, 0.10F, 0.22F, 0.10F, 0.24F) == 0.16F);
    assert(GameTimeAtClipBoundary(0.16F, 0.10F, 0.10F, 0.10F, 0.12F) == 0.16F);

    // The write reaches 144.26° within tolerance in the recorded fight.
    // A later engine rotation should not reopen the completed turn.
    assert(ReachedGoal(144.26F * radiansPerDegree, 138.84F * radiansPerDegree, 5.42F * radiansPerDegree));
    assert(!ReachedGoal(145.67F * radiansPerDegree, 138.84F * radiansPerDegree, 5.42F * radiansPerDegree));
    assert(ReachedGoal(0.0F, 359.0F * radiansPerDegree, radiansPerDegree));
}
