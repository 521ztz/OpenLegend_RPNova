#pragma once

#include <cstdint>

namespace openlegend::platform::sdl3 {

// Polls until either a non-wakeup event is returned or the event queue is empty.
// Extracted as a header-only helper so unit tests can exercise SDL_PollEvent semantics
// (e.g. SDL_EVENT_POLL_SENTINEL written to out_event when returning false) without SDL3.
template <typename Event, typename PollFn, typename GetTypeFn>
bool poll_next_non_wakeup_event(
    PollFn&& poll_fn,
    GetTypeFn&& get_type,
    const std::uint32_t wakeup_type,
    Event& out_event) {
    out_event = {};
    while (poll_fn(out_event)) {
        if (wakeup_type != 0U && get_type(out_event) == wakeup_type) {
            continue;
        }
        return true;
    }
    return false;
}

}  // namespace openlegend::platform::sdl3
