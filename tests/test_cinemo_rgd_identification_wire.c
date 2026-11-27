#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cinemo_rgd_identification_wire_model.h"

static int expect(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", message);
        return 0;
    }
    return 1;
}

static int test_full_group(void)
{
    static const uint8_t expected[] = {
        0x00, 0x4a, 0x00, 0x1e,
        0x00, 0x06, 0x00, 0x00, 0x0f, 0x0e,
        0x00, 0x22, 0x00, 0x01,
        'R', 'o', 'u', 't', 'e', 'G', 'u', 'i', 'd', 'a', 'n', 'c', 'e',
        'D', 'i', 's', 'p', 'l', 'a', 'y', 'C', 'o', 'm', 'p', 'o', 'n', 'e', 'n', 't', 0x00,
        0x00, 0x06, 0x00, 0x02, 0x00, 0x40,
        0x00, 0x06, 0x00, 0x03, 0x00, 0x80,
        0x00, 0x06, 0x00, 0x04, 0x01, 0x00,
        0x00, 0x06, 0x00, 0x05, 0x01, 0x40,
        0x00, 0x06, 0x00, 0x06, 0x00, 0x08
    };
    struct CinemoRgdIdentificationCapabilitiesModel capabilities;
    uint8_t actual[sizeof(expected)];
    size_t size;

    memset(&capabilities, 0, sizeof(capabilities));
    capabilities.maxCurrentRoadNameLength_valid = 1;
    capabilities.maxCurrentRoadNameLength = 64;
    capabilities.maxDestinationNameLength_valid = 1;
    capabilities.maxDestinationNameLength = 128;
    capabilities.maxAfterManeuverRoadNameLength_valid = 1;
    capabilities.maxAfterManeuverRoadNameLength = 256;
    capabilities.maxManeuverDescriptionLength_valid = 1;
    capabilities.maxManeuverDescriptionLength = 320;
    capabilities.maxGuidanceManeuverCapacity_valid = 1;
    capabilities.maxGuidanceManeuverCapacity = 8;

    memset(actual, 0xa5, sizeof(actual));
    size = cinemo_rgd_encode_identification_group(
        actual, sizeof(actual), 0x0f0e, CINEMO_RGD_COMPONENT_NAME, &capabilities);
    return expect(size == sizeof(expected), "full declaration has the recovered size") &&
           expect(memcmp(actual, expected, sizeof(expected)) == 0,
                  "group 30 and parameters 0..6 use big-endian TLV encoding");
}

static int test_minimal_and_sparse_groups(void)
{
    static const uint8_t minimal_prefix[] = {
        0x00, 0x2c, 0x00, 0x1e,
        0x00, 0x06, 0x00, 0x00, 0x00, 0x01,
        0x00, 0x22, 0x00, 0x01
    };
    static const uint8_t sparse_tail[] = {
        0x00, 0x06, 0x00, 0x06, 0x00, 0x08
    };
    struct CinemoRgdIdentificationCapabilitiesModel capabilities;
    uint8_t actual[74];
    size_t size;

    memset(actual, 0xa5, sizeof(actual));
    size = cinemo_rgd_encode_identification_group(
        actual, sizeof(actual), 1, CINEMO_RGD_COMPONENT_NAME, NULL);
    if (!expect(size == 44U, "name-only declaration contains two parameters") ||
        !expect(memcmp(actual, minimal_prefix, sizeof(minimal_prefix)) == 0,
                "minimal group header and required parameters match")) {
        return 0;
    }

    memset(&capabilities, 0, sizeof(capabilities));
    capabilities.maxGuidanceManeuverCapacity_valid = 1;
    capabilities.maxGuidanceManeuverCapacity = 8;
    size = cinemo_rgd_encode_identification_group(
        actual, sizeof(actual), 0xffff, CINEMO_RGD_COMPONENT_NAME, &capabilities);
    return expect(size == 50U, "one optional capability adds six bytes") &&
           expect(actual[1] == 0x32, "sparse group total length is 50") &&
           expect(actual[8] == 0xff && actual[9] == 0xff, "ID 65535 is preserved") &&
           expect(memcmp(actual + 44, sparse_tail, sizeof(sparse_tail)) == 0,
                  "parameter 6 is emitted without parameters 2..5");
}

static int test_safe_rejections(void)
{
    struct CinemoRgdIdentificationCapabilitiesModel capabilities;
    uint8_t actual[74];

    memset(&capabilities, 0, sizeof(capabilities));
    return expect(cinemo_rgd_encode_identification_group(
                      NULL, 4, 1, CINEMO_RGD_COMPONENT_NAME, NULL) == SIZE_MAX,
                  "null output buffer is rejected before writing the group header") &&
           expect(cinemo_rgd_encode_identification_group(
                      actual, sizeof(actual), 0, CINEMO_RGD_COMPONENT_NAME, NULL) == SIZE_MAX,
                  "safe native-compatible model rejects component ID zero") &&
           expect(cinemo_rgd_encode_identification_group(
                      actual, sizeof(actual), 1, NULL, NULL) == SIZE_MAX,
                  "null component name is rejected") &&
           expect(cinemo_rgd_encode_identification_group(
                      actual, sizeof(actual), 1, "", NULL) == SIZE_MAX,
                  "empty component name is rejected") &&
           expect(cinemo_rgd_encode_identification_group(
                      actual, 43, 1, CINEMO_RGD_COMPONENT_NAME, NULL) == SIZE_MAX,
                  "short minimal-group output buffer is rejected") &&
           expect(cinemo_rgd_encode_identification_group(
                      actual, sizeof(actual), 1, CINEMO_RGD_COMPONENT_NAME, &capabilities) == 44U,
                  "zero-valued capability flags omit every optional parameter");
}

int main(void)
{
    if (!test_full_group() || !test_minimal_and_sparse_groups() || !test_safe_rejections()) {
        return 1;
    }
    puts("PASS: IdentificationInformation group 30 full encoding");
    puts("PASS: minimal and sparse RGD capability encoding");
    puts("PASS: safe input and output-boundary checks");
    return 0;
}
