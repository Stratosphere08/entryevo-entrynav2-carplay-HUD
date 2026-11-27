#ifndef CINEMO_RGD_ABI32_MODEL_H
#define CINEMO_RGD_ABI32_MODEL_H

/*
 * Host-testable layout model for the recovered 32-bit ARM EntryEvo ABI.
 *
 * This is NOT the original Cinemo SDK header and must not be used as a
 * drop-in target header. Pointers are represented by 32-bit storage so that
 * sizeof/offsetof checks also run on a 64-bit development host.
 *
 * Raw integer fields use unsigned storage only to preserve their width.
 * Signedness, enum values, time/distance/angle units remain unverified.
 */

#include <stdint.h>

typedef uint32_t CinemoABI32Pointer;
typedef uint8_t CinemoABI32Bool;
typedef uint8_t CinemoABI32Valid;

struct CinemoIAPRouteGuidanceUpdateABI32Model {
    int32_t componentID_count;                         /* 0x00 */
    CinemoABI32Pointer componentID;                    /* 0x04 */
    CinemoABI32Valid routeGuidanceState_valid;         /* 0x08 */
    uint8_t routeGuidanceState;                        /* 0x09 */
    CinemoABI32Valid maneuverState_valid;              /* 0x0a */
    uint8_t maneuverState;                             /* 0x0b */
    CinemoABI32Valid currentRoadName_valid;            /* 0x0c */
    CinemoABI32Pointer currentRoadName;                /* 0x10 */
    CinemoABI32Valid destinationName_valid;            /* 0x14 */
    CinemoABI32Pointer destinationName;                /* 0x18 */
    uint32_t padding_1c;                               /* 0x1c: required alignment gap */
    CinemoABI32Valid estimatedTimeOfArrival_valid;     /* 0x20 */
    uint64_t estimatedTimeOfArrival;                   /* 0x28 */
    CinemoABI32Valid timeRemainingToDestination_valid; /* 0x30 */
    uint64_t timeRemainingToDestination;               /* 0x38 */
    CinemoABI32Valid distanceRemaining_valid;          /* 0x40 */
    uint32_t distanceRemaining;                        /* 0x44 */
    CinemoABI32Valid distanceRemainingString_valid;    /* 0x48 */
    CinemoABI32Pointer distanceRemainingString;        /* 0x4c */
    CinemoABI32Valid distanceRemainingUnits_valid;     /* 0x50 */
    uint8_t distanceRemainingUnits;                    /* 0x51 */
    uint16_t padding_52;                               /* 0x52: required alignment gap */
    CinemoABI32Valid distanceRemainingToNextManeuver_valid; /* 0x54 */
    uint32_t distanceRemainingToNextManeuver;          /* 0x58 */
    CinemoABI32Valid distanceRemainingToNextManeuverString_valid; /* 0x5c */
    CinemoABI32Pointer distanceRemainingToNextManeuverString;     /* 0x60 */
    CinemoABI32Valid distanceRemainingToNextManeuverUnits_valid;  /* 0x64 */
    uint8_t distanceRemainingToNextManeuverUnits;      /* 0x65 */
    int32_t routeGuidanceManeuverCurrentList_count;    /* 0x68 */
    CinemoABI32Pointer routeGuidanceManeuverCurrentList; /* 0x6c */
    CinemoABI32Valid maneuverCount_valid;              /* 0x70 */
    uint16_t maneuverCount;                            /* 0x72 */
    CinemoABI32Valid visibleInApp_valid;               /* 0x74 */
    CinemoABI32Bool visibleInApp;                      /* 0x75 */
};                                                     /* 0x78 */

struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model {
    int32_t componentID_count;                         /* 0x00 */
    CinemoABI32Pointer componentID;                    /* 0x04 */
    uint16_t index;                                    /* 0x08 */
    uint16_t padding_0a;                               /* 0x0a: required alignment gap */
    CinemoABI32Valid maneuverDescription_valid;        /* 0x0c */
    CinemoABI32Pointer maneuverDescription;            /* 0x10 */
    CinemoABI32Valid maneuverType_valid;               /* 0x14 */
    uint8_t maneuverType;                              /* 0x15 */
    uint16_t padding_16;                               /* 0x16: required alignment gap */
    CinemoABI32Valid afterManeuverRoadName_valid;      /* 0x18 */
    CinemoABI32Pointer afterManeuverRoadName;          /* 0x1c */
    CinemoABI32Valid distanceBetweenManeuver_valid;    /* 0x20 */
    uint32_t distanceBetweenManeuver;                  /* 0x24 */
    CinemoABI32Valid distanceBetweenManeuverString_valid; /* 0x28 */
    CinemoABI32Pointer distanceBetweenManeuverString;  /* 0x2c */
    CinemoABI32Valid distanceBetweenManeuverUnits_valid; /* 0x30 */
    uint8_t distanceBetweenManeuverUnits;              /* 0x31 */
    CinemoABI32Valid drivingSide_valid;                /* 0x32 */
    uint8_t drivingSide;                               /* 0x33 */
    CinemoABI32Valid junctionType_valid;               /* 0x34 */
    uint8_t junctionType;                              /* 0x35 */
    int32_t junctionElementAngle_count;                /* 0x38 */
    CinemoABI32Pointer junctionElementAngle;           /* 0x3c */
    CinemoABI32Valid junctionElementExitAngle_valid;   /* 0x40 */
    uint16_t junctionElementExitAngle;                 /* 0x42 */
};                                                     /* 0x44 */

struct CinemoNmeArrayABI32Model {
    CinemoABI32Pointer data;
    int32_t count;
    uint32_t capacity;
    uint32_t growth;
};

struct CinemoNmeStringABI32Model {
    uint8_t storage[12];
};

struct CinemoIAPRouteGuidanceUpdateInternalABI32Model {
    struct CinemoIAPRouteGuidanceUpdateABI32Model public_prefix;
    struct CinemoNmeArrayABI32Model component_ids;     /* 0x78 */
    struct CinemoNmeStringABI32Model string_0;         /* 0x88 */
    struct CinemoNmeStringABI32Model string_1;         /* 0x94 */
    struct CinemoNmeStringABI32Model string_2;         /* 0xa0 */
    struct CinemoNmeStringABI32Model string_3;         /* 0xac */
    struct CinemoNmeArrayABI32Model maneuver_list;     /* 0xb8 */
};                                                     /* 0xc8 */

struct CinemoIAPRouteGuidanceManeuverUpdateInternalABI32Model {
    struct CinemoIAPRouteGuidanceManeuverUpdateABI32Model public_prefix;
    struct CinemoNmeArrayABI32Model component_ids;     /* 0x44 */
    struct CinemoNmeStringABI32Model string_0;         /* 0x54 */
    struct CinemoNmeStringABI32Model string_1;         /* 0x60 */
    struct CinemoNmeStringABI32Model string_2;         /* 0x6c */
    struct CinemoNmeArrayABI32Model junction_angles;   /* 0x78 */
};                                                     /* 0x88 */

struct CinemoOpenRouteGuidanceCallbackSlotABI32Model {
    uint8_t preceding_callbacks[0x34];
    CinemoABI32Pointer route_guidance_callback;        /* 0x34 */
};

struct CinemoIAPRouteGuidanceVTableABI32Model {
    CinemoABI32Pointer update;                         /* 0x00 */
    CinemoABI32Pointer maneuver_update;                /* 0x04 */
};

#endif
