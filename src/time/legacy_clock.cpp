#include "openlegend/time/legacy_clock.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <thread>

namespace openlegend::timing {
namespace {

NODISCARD std::chrono::nanoseconds saturating_add_ns(
    const std::chrono::nanoseconds lhs,
    const std::chrono::nanoseconds rhs) noexcept {
    if (rhs <= std::chrono::nanoseconds::zero()) {
        return lhs;
    }
    constexpr auto kMax = std::chrono::nanoseconds::max().count();
    if (lhs.count() > kMax - rhs.count()) {
        return std::chrono::nanoseconds::max();
    }
    return std::chrono::nanoseconds{lhs.count() + rhs.count()};
}

NODISCARD std::chrono::nanoseconds saturating_mul_ns(
    const std::chrono::nanoseconds duration,
    const std::uint32_t factor) noexcept {
    if (duration <= std::chrono::nanoseconds::zero() || factor == 0U) {
        return std::chrono::nanoseconds::zero();
    }
    constexpr auto kMax = std::chrono::nanoseconds::max().count();
    const auto d = duration.count();
    if (d > kMax / static_cast<std::int64_t>(factor)) {
        return std::chrono::nanoseconds::max();
    }
    return std::chrono::nanoseconds{d * static_cast<std::int64_t>(factor)};
}

NODISCARD std::chrono::nanoseconds default_fade_frame_period() noexcept {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::duration<long double>{
            static_cast<long double>(kVgaClocksPerFrame) /
            static_cast<long double>(kVgaPixelClock)});
}

}  // namespace

ScaledGameClock::ScaledGameClock(
    const std::chrono::steady_clock::time_point initial_time) noexcept
    : last_real_time_(initial_time) {}

void ScaledGameClock::advance_to(
    const std::chrono::steady_clock::time_point now) noexcept {
    if (now <= last_real_time_) {
        return;
    }
    if (!paused_) {
        const auto delta = std::chrono::duration_cast<std::chrono::nanoseconds>(
            now - last_real_time_);
        game_elapsed_ = saturating_add_ns(
            game_elapsed_, saturating_mul_ns(delta, multiplier_));
    }
    last_real_time_ = now;
}

void ScaledGameClock::set_multiplier(
    const std::uint32_t multiplier,
    const std::chrono::steady_clock::time_point now) noexcept {
    advance_to(now);
    multiplier_ = std::clamp(multiplier, kMinMultiplier, kMaxMultiplier);
}

void ScaledGameClock::pause(
    const std::chrono::steady_clock::time_point now) noexcept {
    advance_to(now);
    paused_ = true;
}

void ScaledGameClock::resume(
    const std::chrono::steady_clock::time_point now) noexcept {
    last_real_time_ = now;
    paused_ = false;
}

std::chrono::nanoseconds ScaledGameClock::elapsed_at(
    const std::chrono::steady_clock::time_point now) const noexcept {
    if (paused_ || now <= last_real_time_) {
        return game_elapsed_;
    }
    const auto delta = std::chrono::duration_cast<std::chrono::nanoseconds>(
        now - last_real_time_);
    return saturating_add_ns(
        game_elapsed_, saturating_mul_ns(delta, multiplier_));
}

std::chrono::nanoseconds ScaledGameClock::real_time_for_game_duration(
    const std::chrono::nanoseconds game_duration) const noexcept {
    if (game_duration <= std::chrono::nanoseconds::zero()) {
        return std::chrono::nanoseconds::zero();
    }
    if (multiplier_ <= 1U) {
        return game_duration;
    }
    const auto mult = static_cast<std::int64_t>(multiplier_);
    const auto count = game_duration.count();
    const auto quotient = count / mult;
    const auto remainder = count % mult;
    return std::chrono::nanoseconds{remainder == 0 ? quotient : quotient + 1};
}

SteadyBiosTickSource::SteadyBiosTickSource() noexcept
    : origin_(std::chrono::steady_clock::now()) {}

SteadyBiosTickSource::SteadyBiosTickSource(const ScaledGameClock& clock) noexcept
    : origin_(std::chrono::steady_clock::now()),
      clock_(&clock) {}

std::chrono::nanoseconds SteadyBiosTickSource::elapsed_at(
    const std::chrono::steady_clock::time_point now) const noexcept {
    if (clock_ != nullptr) {
        return clock_->elapsed_at(now);
    }
    if (now <= origin_) {
        return std::chrono::nanoseconds::zero();
    }
    return std::chrono::duration_cast<std::chrono::nanoseconds>(now - origin_);
}

std::uint32_t SteadyBiosTickSource::tick() const noexcept {
    return tick_at(std::chrono::steady_clock::now());
}

std::uint32_t SteadyBiosTickSource::tick_at(
    const std::chrono::steady_clock::time_point now) const noexcept {
    const auto elapsed = std::chrono::duration<long double>(elapsed_at(now));
    const auto exact_ticks =
        elapsed.count() * static_cast<long double>(kPitInputFrequency) /
        static_cast<long double>(kPitDivisor);
    const auto whole_ticks = static_cast<std::uint64_t>(std::floor(exact_ticks));
    return static_cast<std::uint32_t>(whole_ticks % kBiosTicksPerDay);
}

std::chrono::steady_clock::time_point
SteadyBiosTickSource::next_tick_deadline() const noexcept {
    const auto now = std::chrono::steady_clock::now();
    return now + std::chrono::ceil<std::chrono::steady_clock::duration>(
        time_until_next_tick_at(now));
}

std::chrono::nanoseconds SteadyBiosTickSource::time_until_next_tick() const noexcept {
    return time_until_next_tick_at(std::chrono::steady_clock::now());
}

std::chrono::nanoseconds SteadyBiosTickSource::time_until_next_tick_at(
    const std::chrono::steady_clock::time_point now) const noexcept {
    const auto elapsed_ns = elapsed_at(now);
    const auto elapsed = std::chrono::duration<long double>(elapsed_ns);
    const auto exact_ticks =
        elapsed.count() * static_cast<long double>(kPitInputFrequency) /
        static_cast<long double>(kPitDivisor);
    const auto next_tick = std::floor(exact_ticks) + 1.0L;
    const auto next_tick_offset = std::chrono::duration<long double>{
        next_tick * static_cast<long double>(kPitDivisor) /
        static_cast<long double>(kPitInputFrequency)};
    const auto next_tick_ns =
        std::chrono::ceil<std::chrono::nanoseconds>(next_tick_offset);
    if (next_tick_ns <= elapsed_ns) {
        return std::chrono::nanoseconds::zero();
    }
    const auto remaining_game_ns = next_tick_ns - elapsed_ns;
    if (clock_ != nullptr) {
        return clock_->real_time_for_game_duration(remaining_game_ns);
    }
    return remaining_game_ns;
}

void SteadyBiosTickSource::idle() noexcept {
    if (clock_ != nullptr && clock_->paused()) {
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
        return;
    }
    std::this_thread::sleep_until(next_tick_deadline());
}

SteadyFadeFrameSource::SteadyFadeFrameSource() noexcept
    : SteadyFadeFrameSource(default_fade_frame_period()) {}

SteadyFadeFrameSource::SteadyFadeFrameSource(
    const std::chrono::nanoseconds frame_period) noexcept
    : origin_(std::chrono::steady_clock::now()),
      frame_period_(frame_period > std::chrono::nanoseconds::zero()
              ? frame_period
              : std::chrono::nanoseconds{1}) {}

SteadyFadeFrameSource::SteadyFadeFrameSource(const ScaledGameClock& clock) noexcept
    : SteadyFadeFrameSource(clock, default_fade_frame_period()) {}

SteadyFadeFrameSource::SteadyFadeFrameSource(
    const ScaledGameClock& clock,
    const std::chrono::nanoseconds frame_period) noexcept
    : origin_(std::chrono::steady_clock::now()),
      frame_period_(frame_period > std::chrono::nanoseconds::zero()
              ? frame_period
              : std::chrono::nanoseconds{1}),
      clock_(&clock) {}

std::chrono::nanoseconds SteadyFadeFrameSource::elapsed_at(
    const std::chrono::steady_clock::time_point now) const noexcept {
    if (clock_ != nullptr) {
        return clock_->elapsed_at(now);
    }
    if (now <= origin_) {
        return std::chrono::nanoseconds::zero();
    }
    return std::chrono::duration_cast<std::chrono::nanoseconds>(now - origin_);
}

std::uint32_t SteadyFadeFrameSource::tick() const noexcept {
    return tick_at(std::chrono::steady_clock::now());
}

std::uint32_t SteadyFadeFrameSource::tick_at(
    const std::chrono::steady_clock::time_point now) const noexcept {
    const auto elapsed = elapsed_at(now);
    return static_cast<std::uint32_t>(
        static_cast<std::uint64_t>(elapsed.count() / frame_period_.count()));
}

std::chrono::nanoseconds SteadyFadeFrameSource::time_until_next_tick_at(
    const std::chrono::steady_clock::time_point now) const noexcept {
    const auto elapsed = elapsed_at(now);
    const auto next_frame = elapsed.count() / frame_period_.count() + 1;
    const auto next_frame_ns = frame_period_ * next_frame;
    if (next_frame_ns <= elapsed) {
        return std::chrono::nanoseconds::zero();
    }
    const auto remaining_game_ns = next_frame_ns - elapsed;
    if (clock_ != nullptr) {
        return clock_->real_time_for_game_duration(remaining_game_ns);
    }
    return remaining_game_ns;
}

void SteadyFadeFrameSource::idle() noexcept {
    if (clock_ != nullptr && clock_->paused()) {
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    std::this_thread::sleep_until(
        now + std::chrono::ceil<std::chrono::steady_clock::duration>(
            time_until_next_tick_at(now)));
}

std::int32_t legacy_delay_tick_count(const std::int32_t argument) noexcept {
    return argument / 40 + 1;
}

std::uint32_t wait_for_tick_change(
    TickSource& source, const std::uint32_t captured_tick) noexcept {
    auto current = source.tick();
    while (current == captured_tick) {
        source.idle();
        current = source.tick();
    }
    return current;
}

void wait_for_next_tick(TickSource& source) noexcept {
    const auto captured_tick = source.tick();
    static_cast<void>(wait_for_tick_change(source, captured_tick));
}

void legacy_delay(TickSource& source, const std::int32_t argument) noexcept {
    const auto wait_count = legacy_delay_tick_count(argument);
    for (std::int32_t elapsed = 0; elapsed < wait_count; ++elapsed) {
        wait_for_next_tick(source);
    }
}

}  // namespace openlegend::timing
