#ifndef CINEMO_RGD_IDENTIFICATION_WIRE_MODEL_H
#define CINEMO_RGD_IDENTIFICATION_WIRE_MODEL_H

/*
 * Host-testable model of EntryEvo's RouteGuidanceDisplayComponent
 * IdentificationInformation group. This is a wire-format reference, not an
 * original Cinemo header and not a description of an in-memory SDK structure.
 *
 * Recovered native behavior:
 *   - AddGroup(30, component)
 *   - parameter 0: component ID, uint16 big endian
 *   - parameter 1: configured component name, including terminating NUL
 *   - parameters 2..6: optional uint16 capabilities, big endian
 *
 * The native configuration enumerator visits IDs 1..65535. This safe model
 * intentionally rejects zero; that does not claim every iAP2 receiver rejects
 * zero on the wire. It also rejects length overflow instead of reproducing
 * any possible 16-bit truncation in the original implementation.
 */

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define CINEMO_RGD_IDENTIFICATION_GROUP_ID 30U
#define CINEMO_RGD_COMPONENT_NAME "RouteGuidanceDisplayComponent"

struct CinemoRgdIdentificationCapabilitiesModel {
    uint8_t maxCurrentRoadNameLength_valid;
    uint16_t maxCurrentRoadNameLength;
    uint8_t maxDestinationNameLength_valid;
    uint16_t maxDestinationNameLength;
    uint8_t maxAfterManeuverRoadNameLength_valid;
    uint16_t maxAfterManeuverRoadNameLength;
    uint8_t maxManeuverDescriptionLength_valid;
    uint16_t maxManeuverDescriptionLength;
    uint8_t maxGuidanceManeuverCapacity_valid;
    uint16_t maxGuidanceManeuverCapacity;
};

static size_t cinemo_rgd_wire_append_param(
    uint8_t *out,
    size_t capacity,
    size_t offset,
    uint16_t parameter_id,
    const uint8_t *payload,
    uint16_t payload_length)
{
    size_t required = (size_t)payload_length + 4U;
    uint16_t total_length;

    if (payload_length > UINT16_MAX - 4U || offset > SIZE_MAX - required) {
        return SIZE_MAX;
    }
    if (out == NULL || offset > capacity || capacity - offset < required) {
        return SIZE_MAX;
    }
    total_length = (uint16_t)required;
    out[offset + 0] = (uint8_t)(total_length >> 8);
    out[offset + 1] = (uint8_t)(total_length & 0xffU);
    out[offset + 2] = (uint8_t)(parameter_id >> 8);
    out[offset + 3] = (uint8_t)(parameter_id & 0xffU);
    if (payload_length != 0U) {
        memcpy(out + offset + 4U, payload, payload_length);
    }
    return offset + required;
}

static size_t cinemo_rgd_wire_append_u16_param(
    uint8_t *out,
    size_t capacity,
    size_t offset,
    uint16_t parameter_id,
    uint16_t value)
{
    uint8_t payload[2];

    payload[0] = (uint8_t)(value >> 8);
    payload[1] = (uint8_t)(value & 0xffU);
    return cinemo_rgd_wire_append_param(out, capacity, offset, parameter_id, payload, 2U);
}

static size_t cinemo_rgd_encode_identification_group(
    uint8_t *out,
    size_t capacity,
    uint16_t component_id,
    const char *component_name,
    const struct CinemoRgdIdentificationCapabilitiesModel *capabilities)
{
    size_t name_length;
    size_t payload_length;
    size_t total_length;
    size_t offset;

    if (out == NULL || component_id == 0U || component_name == NULL || component_name[0] == '\0') {
        return SIZE_MAX;
    }
    name_length = strlen(component_name) + 1U;
    if (name_length > UINT16_MAX - 4U) {
        return SIZE_MAX;
    }

    payload_length = 6U + 4U + name_length;
    if (capabilities != NULL) {
        payload_length += (capabilities->maxCurrentRoadNameLength_valid != 0U) ? 6U : 0U;
        payload_length += (capabilities->maxDestinationNameLength_valid != 0U) ? 6U : 0U;
        payload_length += (capabilities->maxAfterManeuverRoadNameLength_valid != 0U) ? 6U : 0U;
        payload_length += (capabilities->maxManeuverDescriptionLength_valid != 0U) ? 6U : 0U;
        payload_length += (capabilities->maxGuidanceManeuverCapacity_valid != 0U) ? 6U : 0U;
    }
    if (payload_length > UINT16_MAX - 4U || capacity < 4U) {
        return SIZE_MAX;
    }

    total_length = payload_length + 4U;
    out[0] = (uint8_t)(total_length >> 8);
    out[1] = (uint8_t)(total_length & 0xffU);
    out[2] = 0;
    out[3] = CINEMO_RGD_IDENTIFICATION_GROUP_ID;
    offset = 4U;
    offset = cinemo_rgd_wire_append_u16_param(out, capacity, offset, 0U, component_id);
    if (offset == SIZE_MAX) {
        return SIZE_MAX;
    }
    offset = cinemo_rgd_wire_append_param(
        out, capacity, offset, 1U, (const uint8_t *)component_name, (uint16_t)name_length);
    if (offset == SIZE_MAX) {
        return SIZE_MAX;
    }

    if (capabilities != NULL) {
#define APPEND_OPTIONAL_U16(parameter_id, member)                                      \
        do {                                                                            \
            if (capabilities->member##_valid != 0U) {                                   \
                offset = cinemo_rgd_wire_append_u16_param(                              \
                    out, capacity, offset, (parameter_id), capabilities->member);       \
                if (offset == SIZE_MAX) {                                               \
                    return SIZE_MAX;                                                    \
                }                                                                       \
            }                                                                           \
        } while (0)
        APPEND_OPTIONAL_U16(2U, maxCurrentRoadNameLength);
        APPEND_OPTIONAL_U16(3U, maxDestinationNameLength);
        APPEND_OPTIONAL_U16(4U, maxAfterManeuverRoadNameLength);
        APPEND_OPTIONAL_U16(5U, maxManeuverDescriptionLength);
        APPEND_OPTIONAL_U16(6U, maxGuidanceManeuverCapacity);
#undef APPEND_OPTIONAL_U16
    }
    return offset;
}

#endif
