#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>

namespace stereo_profile
{
// One present interval, on the presenting thread. Markers and HUD are exclusive
// child intervals. In particular a marker nested inside a widget is not also
// charged to the widget, Prepare or World. No counters on individual draws.
enum class Phase : unsigned { Setup, Prepare, World, Finish, Hud, Markers, Outside, Inactive };
constexpr unsigned kPerEye = static_cast<unsigned>(Phase::Outside);
constexpr unsigned kOutside = 2 * kPerEye, kLanes = kOutside + 3;
constexpr unsigned kSamples = 360;
constexpr unsigned Lane(unsigned eye, Phase phase) noexcept
{
    if (eye == 2)
        return kOutside + (phase == Phase::Hud ? 1 : phase == Phase::Markers ? 2 : 0);
    return phase == Phase::Outside ? kOutside : eye * kPerEye + static_cast<unsigned>(phase);
}

struct Stamp
{
    uint64_t ticks{}, cycles{};
    uint32_t draws{};
};

struct Interval
{
    uint64_t ticks{}, cycles{}, draws{}, calls{};
    void add(const Interval& other) noexcept
    {
        ticks += other.ticks;
        cycles += other.cycles;
        draws += other.draws;
        calls += other.calls;
    }
};

struct Frame
{
    Interval lanes[kLanes]{};
    Stamp previous{};
    Phase phase = Phase::Inactive;
    unsigned eye{2}, mask{}, nesting{};
    uint64_t serial{};
    bool bad{};

    void begin(Stamp start) noexcept
    {
        *this = {};
        previous = start;
        phase = Phase::Outside;
    }

    void move(Phase next, Stamp now, bool entered = true) noexcept
    {
        if (phase == Phase::Inactive || now.ticks < previous.ticks ||
            now.cycles < previous.cycles || now.draws < previous.draws)
        {
            bad = true;
            return;
        }
        auto& part = lanes[Lane(eye, phase)];
        part.ticks += now.ticks - previous.ticks;
        part.cycles += now.cycles - previous.cycles;
        part.draws += now.draws - previous.draws;
        previous = now;
        phase = next;
        if (entered && next != Phase::Inactive)
            ++lanes[Lane(eye, next)].calls;
    }

    void startEye(unsigned index, uint64_t id, Stamp now) noexcept
    {
        if (phase != Phase::Outside || index > 1 || (mask & (1u << index)) ||
            !id || (serial && id != serial))
        {
            bad = true;
            return;
        }
        eye = index;
        serial = id;
        move(Phase::Setup, now);
    }

    void stage(Phase next, Stamp now) noexcept
    {
        if (nesting || !((phase == Phase::Setup && next == Phase::Prepare) ||
                         (phase == Phase::Prepare && next == Phase::World) ||
                         (phase == Phase::World && next == Phase::Finish)))
            bad = true;
        else
            move(next, now);
    }

    Phase enter(Phase child, Stamp now) noexcept
    {
        const Phase parent = phase;
        ++nesting;
        move(child, now);
        return parent;
    }

    void leave(Phase parent, Stamp now) noexcept
    {
        if (!nesting || (phase != Phase::Hud && phase != Phase::Markers))
            bad = true;
        else
        {
            --nesting;
            move(parent, now, false);
        }
    }

    void endEye(bool captured, Stamp now) noexcept
    {
        if (!captured || phase != Phase::Finish || nesting)
            bad = true;
        else
        {
            mask |= 1u << eye;
            move(Phase::Outside, now, false);
            eye = 2;
        }
    }

    bool end(Stamp now) noexcept
    {
        if (phase == Phase::Outside)
            move(Phase::Inactive, now, false);
        else
            bad = true;
        phase = Phase::Inactive;
        return !bad && mask == 3 && serial && !nesting;
    }
};

struct Summary
{
    double meanMs{}, p95Ms{}, millionCycles{}, draws{}, calls{};
};

struct Series
{
    Interval sum{};
    uint64_t ticks[kSamples]{};
    void add(unsigned n, const Interval& v) noexcept
    {
        ticks[n] = v.ticks;
        sum.add(v);
    }
    // Worker only. The render thread no longer owns this series.
    Summary summarize(double ticksPerMs) noexcept
    {
        std::sort(ticks, ticks + kSamples);
        return {sum.ticks / ticksPerMs / kSamples, ticks[(95*kSamples + 99)/100 - 1] / ticksPerMs,
                sum.cycles / (1.e6 * kSamples), double(sum.draws) / kSamples, double(sum.calls) / kSamples};
    }
};

struct Run
{
    Series lanes[kLanes]{}, eyes[2]{}, outside{}, total{};
    uint64_t thread100ns{}, lastSerial{};
    unsigned count{}, rejected{};
    bool cpuAvailable{true};

    void reset() noexcept
    {
        // The samples are overwritten before publication. Avoid a large temporary on the game stack.
        for (auto& lane : lanes) lane.sum = {};
        for (auto& eye : eyes) eye.sum = {};
        outside.sum = total.sum = {};
        thread100ns = lastSerial = count = rejected = 0;
        cpuAvailable = true;
    }

    bool append(const Frame& f, uint64_t cpuBegin, uint64_t cpuEnd) noexcept
    {
        if (count >= kSamples || f.bad || f.phase != Phase::Inactive ||
            f.mask != 3 || f.serial <= lastSerial) return false;
        Interval whole{};
        for (unsigned e = 0; e < 2; ++e)
        {
            Interval side{};
            for (unsigned i = e*kPerEye; i < (e+1)*kPerEye; ++i)
            {
                lanes[i].add(count, f.lanes[i]);
                side.add(f.lanes[i]);
            }
            eyes[e].add(count, side);
            whole.add(side);
        }
        Interval other{};
        for (unsigned i = kOutside; i < kLanes; ++i)
        {
            lanes[i].add(count, f.lanes[i]);
            other.add(f.lanes[i]);
        }
        outside.add(count, other);
        whole.add(other);
        total.add(count, whole);
        if (!cpuBegin || cpuEnd < cpuBegin) cpuAvailable = false;
        else thread100ns += cpuEnd - cpuBegin;
        lastSerial = f.serial;
        ++count;
        return true;
    }
};

enum class State { Idle, Requested, Running, Cancel, Pending, Reporting, Complete, Unavailable };
constexpr bool Busy(State s) noexcept
{
    return s == State::Requested || s == State::Running || s == State::Cancel ||
           s == State::Pending || s == State::Reporting;
}

struct Results
{
    Summary eyes[2]{}, outside{}, total{};
    double cpuMs{}, offCpuMs{};
    bool cpuAvailable{};
};
inline Results Summarize(Run& run, double ticksPerMs) noexcept
{
    Results out{};
    if (run.count != kSamples || !(ticksPerMs > 0)) return out;
    out.total = run.total.summarize(ticksPerMs);
    out.outside = run.outside.summarize(ticksPerMs);
    for (unsigned e=0; e<2; ++e) out.eyes[e] = run.eyes[e].summarize(ticksPerMs);
    // GetThreadTimes has coarse accounting. Only use its aggregate across
    // complete intervals. Never convert variable-rate CPU cycles to milliseconds.
    out.cpuMs = run.thread100ns / (10000.0 * kSamples);
    out.offCpuMs = out.total.meanMs - out.cpuMs;
    out.cpuAvailable = run.cpuAvailable && out.cpuMs > 0 && out.offCpuMs >= 0;
    return out;
}

// The F1 menu requests a run. Present owns the series until Pending. The
// worker publishes results for F1 only after writing the complete report.
inline std::atomic<State> state{State::Idle};
inline std::atomic<unsigned> progress{0};
inline Results results{};
inline Run run{};
} // namespace stereo_profile
