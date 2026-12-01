#include "native/radiation_cache.hpp"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <optional>

namespace {

void check(bool condition, const char* message) {
    INFO(message);
    CHECK(condition);
}

} // namespace

TEST_CASE("fallout4.native_led.radiation_cache.unknown_zero_positive_and_lifecycle_race",
    "[unit][fallout4][native_led]") {
    using fallout4_adapter::native::RadiationCountCache;

    RadiationCountCache cache;
    check(!cache.current_count(), "startup count remains unknown until a real event");
    check(cache.enable(), "admitted gameplay enables event publication");
    check(!cache.current_count(), "enabling does not fabricate zero exposure");

    const auto zero_token = cache.capture_event_token();
    const auto zero_token_value = zero_token.value_or(RadiationCountCache::EventToken{});
    check(zero_token.has_value() && cache.publish(zero_token_value, 0U),
        "a real zero-count event establishes known zero");
    check(cache.current_count() == 0U, "known zero remains distinct from unknown");

    const auto positive_token = cache.capture_event_token();
    const auto positive_token_value = positive_token.value_or(RadiationCountCache::EventToken{});
    check(positive_token.has_value() && cache.publish(positive_token_value, 3U),
        "a real positive source count is published");
    check(cache.current_count() == 3U, "positive source count is copied without scaling");

    const auto unavailable_token = cache.capture_event_token();
    const auto unavailable_token_value =
        unavailable_token.value_or(RadiationCountCache::EventToken{});
    check(unavailable_token.has_value() && cache.publish(unavailable_token_value, std::nullopt),
        "a source event without a value explicitly withdraws cached knowledge");
    check(!cache.current_count(), "unavailable source data must not retain positive exposure");

    const auto stale_token = cache.capture_event_token();
    const auto stale_token_value = stale_token.value_or(RadiationCountCache::EventToken{});
    check(stale_token.has_value(), "an admitted cache exposes an event token");
    check(cache.invalidate(), "load lifecycle advances generation");
    check(!cache.current_count(), "lifecycle invalidation clears knowledge immediately");
    check(cache.enable(), "fresh admitted gameplay opens the new generation");
    check(!cache.publish(stale_token_value, 8U),
        "a pre-reset event cannot publish across invalidation and re-enable");
    check(!cache.current_count(), "the stale publication cannot restore old radiation");
}

TEST_CASE("fallout4.native_led.radiation_cache.generation_exhaustion_disables_without_wrap",
    "[unit][fallout4][native_led]") {
    using fallout4_adapter::native::RadiationCountCache;

    RadiationCountCache cache{RadiationCountCache::maximum_generation};
    check(cache.enable(), "the final valid lifecycle generation can be admitted");
    const auto token = cache.capture_event_token();
    const auto token_value = token.value_or(RadiationCountCache::EventToken{});
    check(token.has_value() && cache.publish(token_value, 2U),
        "final generation accepts its current event");
    check(!cache.invalidate(), "exhaustion disables publication instead of wrapping");
    const auto snapshot = cache.snapshot();
    check(snapshot.exhausted && !snapshot.accepting && !snapshot.known,
        "exhausted generation is disabled and unknown");
    check(!cache.enable() && !cache.capture_event_token(),
        "an exhausted cache cannot be re-enabled");
    check(!cache.publish(token_value, 7U), "the final old event cannot cross exhaustion");
}
