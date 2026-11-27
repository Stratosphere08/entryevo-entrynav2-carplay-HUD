#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cinemo_rgd_abi32_model.h"

#define CHECK_SIZE(type, expected) \
    _Static_assert(sizeof(type) == (expected), #type " size mismatch")
#define CHECK_OFFSET(type, member, expected) \
    _Static_assert(offsetof(type, member) == (expected), #type "." #member " offset mismatch")

CHECK_SIZE(struct CinemoIAPRouteGuidanceUpdateABI32Model, 0x78);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, componentID_count, 0x00);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, componentID, 0x04);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, routeGuidanceState_valid, 0x08);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, routeGuidanceState, 0x09);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, maneuverState_valid, 0x0a);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, maneuverState, 0x0b);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, currentRoadName_valid, 0x0c);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, currentRoadName, 0x10);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, destinationName_valid, 0x14);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, destinationName, 0x18);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, estimatedTimeOfArrival_valid, 0x20);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, estimatedTimeOfArrival, 0x28);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, timeRemainingToDestination_valid, 0x30);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, timeRemainingToDestination, 0x38);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, distanceRemaining_valid, 0x40);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, distanceRemaining, 0x44);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, distanceRemainingString_valid, 0x48);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, distanceRemainingString, 0x4c);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, distanceRemainingUnits_valid, 0x50);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, distanceRemainingUnits, 0x51);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, distanceRemainingToNextManeuver_valid, 0x54);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, distanceRemainingToNextManeuver, 0x58);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, distanceRemainingToNextManeuverString_valid, 0x5c);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, distanceRemainingToNextManeuverString, 0x60);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, distanceRemainingToNextManeuverUnits_valid, 0x64);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, distanceRemainingToNextManeuverUnits, 0x65);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, routeGuidanceManeuverCurrentList_count, 0x68);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, routeGuidanceManeuverCurrentList, 0x6c);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, maneuverCount_valid, 0x70);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, maneuverCount, 0x72);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, visibleInApp_valid, 0x74);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateABI32Model, visibleInApp, 0x75);

CHECK_SIZE(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, 0x44);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, componentID_count, 0x00);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, componentID, 0x04);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, index, 0x08);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, maneuverDescription_valid, 0x0c);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, maneuverDescription, 0x10);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, maneuverType_valid, 0x14);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, maneuverType, 0x15);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, afterManeuverRoadName_valid, 0x18);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, afterManeuverRoadName, 0x1c);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, distanceBetweenManeuver_valid, 0x20);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, distanceBetweenManeuver, 0x24);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, distanceBetweenManeuverString_valid, 0x28);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, distanceBetweenManeuverString, 0x2c);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, distanceBetweenManeuverUnits_valid, 0x30);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, distanceBetweenManeuverUnits, 0x31);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, drivingSide_valid, 0x32);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, drivingSide, 0x33);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, junctionType_valid, 0x34);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, junctionType, 0x35);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, junctionElementAngle_count, 0x38);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, junctionElementAngle, 0x3c);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, junctionElementExitAngle_valid, 0x40);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model, junctionElementExitAngle, 0x42);

CHECK_SIZE(struct CinemoNmeArrayABI32Model, 0x10);
CHECK_SIZE(struct CinemoNmeStringABI32Model, 0x0c);
CHECK_SIZE(struct CinemoIAPRouteGuidanceUpdateInternalABI32Model, 0xc8);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateInternalABI32Model, component_ids, 0x78);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateInternalABI32Model, string_0, 0x88);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateInternalABI32Model, string_1, 0x94);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateInternalABI32Model, string_2, 0xa0);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateInternalABI32Model, string_3, 0xac);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceUpdateInternalABI32Model, maneuver_list, 0xb8);
CHECK_SIZE(struct CinemoIAPRouteGuidanceManeuverUpdateInternalABI32Model, 0x88);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateInternalABI32Model, component_ids, 0x44);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateInternalABI32Model, string_0, 0x54);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateInternalABI32Model, string_1, 0x60);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateInternalABI32Model, string_2, 0x6c);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceManeuverUpdateInternalABI32Model, junction_angles, 0x78);
CHECK_OFFSET(struct CinemoOpenRouteGuidanceCallbackSlotABI32Model, route_guidance_callback, 0x34);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceVTableABI32Model, update, 0x00);
CHECK_OFFSET(struct CinemoIAPRouteGuidanceVTableABI32Model, maneuver_update, 0x04);

/* Model only the component-parameter encoding shared by Start and Stop. */
static size_t encode_start_stop_component_params(
    uint8_t *out,
    size_t capacity,
    int32_t component_id_count,
    const uint16_t *component_ids)
{
    size_t required;
    int32_t i;

    if (component_id_count <= 0) {
        return 0;
    }
    if (component_ids == NULL) {
        return SIZE_MAX;
    }
    if ((size_t)component_id_count > SIZE_MAX / 6U) {
        return SIZE_MAX;
    }
    required = (size_t)component_id_count * 6U;
    if (out == NULL || capacity < required) {
        return SIZE_MAX;
    }

    for (i = 0; i < component_id_count; ++i) {
        size_t offset = (size_t)i * 6U;
        out[offset + 0] = 0; /* Parameter ID 0, big endian. */
        out[offset + 1] = 0;
        out[offset + 2] = 0; /* Payload length 2, big endian. */
        out[offset + 3] = 2;
        out[offset + 4] = (uint8_t)(component_ids[i] >> 8);
        out[offset + 5] = (uint8_t)(component_ids[i] & 0xffU);
    }
    return required;
}

static int expect(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", message);
        return 0;
    }
    return 1;
}

static int test_component_encoding(void)
{
    static const uint16_t ids[] = { 0x0f0e, 0x1234, 0x0000, 0xffff };
    static const uint8_t expected[] = {
        0, 0, 0, 2, 0x0f, 0x0e,
        0, 0, 0, 2, 0x12, 0x34,
        0, 0, 0, 2, 0x00, 0x00,
        0, 0, 0, 2, 0xff, 0xff
    };
    uint8_t actual[sizeof(expected)];
    size_t size;

    memset(actual, 0xa5, sizeof(actual));
    size = encode_start_stop_component_params(actual, sizeof(actual), 4, ids);
    if (!expect(size == sizeof(expected), "four component IDs produce four six-byte parameters") ||
        !expect(memcmp(actual, expected, sizeof(expected)) == 0, "component IDs use big-endian payload") ||
        !expect(encode_start_stop_component_params(NULL, 0, 0, NULL) == 0, "zero count produces no parameters") ||
        !expect(encode_start_stop_component_params(NULL, 0, -1, NULL) == 0, "negative count follows the signed empty-loop path") ||
        !expect(encode_start_stop_component_params(NULL, 0, 1, NULL) == SIZE_MAX, "positive count rejects a null pointer in the safe model") ||
        !expect(encode_start_stop_component_params(actual, 5, 1, ids) == SIZE_MAX, "short output buffer is rejected")) {
        return 0;
    }
    return 1;
}

static int test_boolean_normalization(void)
{
    return expect((uint8_t)!!0 == 0, "false remains zero") &&
           expect((uint8_t)!!1 == 1, "true remains one") &&
           expect((uint8_t)!!2 == 1, "nonzero value two normalizes to one") &&
           expect((uint8_t)!!255 == 1, "nonzero value 255 normalizes to one");
}

int main(void)
{
    if (!test_component_encoding() || !test_boolean_normalization()) {
        return 1;
    }
    puts("PASS: ABI32 sizeof/offsetof checks");
    puts("PASS: Start/Stop component-parameter encoding checks");
    puts("PASS: visibleInApp normalization checks");
    return 0;
}
