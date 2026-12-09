#pragma once

#include <atomic>

// NGX exposes no DLSS-G model hint on this evaluation path. These are
// persistent NVIDIA application profile requests, never a live model report.
namespace dlssg_profile
{
    enum Preset { Default, A, B, Custom };

    struct Value
    {
        unsigned data = 0;
        bool local = false; // an explicit user override on this profile
        bool operator==(const Value&) const = default;
    };

    struct Profile
    {
        char name[512]{};
        unsigned apps = 0;
        Value enabled{}, model{};
        bool operator==(const Profile&) const = default;

        constexpr int selection() const
        {
            if (!enabled.local && !model.local)
                return Default;
            if (enabled.local && enabled.data == 1 && model.local &&
                (model.data == A || model.data == B))
                return static_cast<int>(model.data);
            return Custom;
        }
    };

    struct Result
    {
        Profile profile{};
        char message[256]{};
        bool ready = false;
    };

    // One menu producer and one worker. Each side has exclusive access to
    // the payload until publishing the next state. No driver calls on Present.
    class Mailbox
    {
        enum State { Idle, Queued, Working, Complete };
        std::atomic<State> state{Idle};
        Result result{};
        int request = -1;

    public:
        bool read() { return submit(-1); }

        bool apply(int preset)
        {
            return state.load() == Idle && result.ready &&
                preset >= Default && preset <= B &&
                preset != result.profile.selection() && submit(preset);
        }

        bool receive(Result& out)
        {
            if (state.load() != Complete)
                return false;
            out = result;
            state.store(Idle);
            return true;
        }

        template<class Run> void poll(Run run)
        {
            if (state.load() != Queued)
                return;
            State expected = Queued;
            if (state.compare_exchange_strong(expected, Working))
            {
                result = run(request, result.profile);
                state.store(Complete);
            }
        }

    private:
        bool submit(int preset)
        {
            if (state.load() != Idle)
                return false;
            request = preset;
            state.store(Queued);
            return true;
        }
    };

    inline Mailbox mailbox;
    void Poll();
}
