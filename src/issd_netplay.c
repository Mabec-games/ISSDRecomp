/*
 * ISS Deluxe (SLES-00511) netplay policy: the match profile and its host
 * qualification catalog.
 *
 * Match view. Both players always see the same picture: the match is 16:9
 * when the HOST has "Widescreen 16:9" switched on, 4:3 otherwise
 * (aspect_follows_settings_feature). The widescreen renderer then runs in
 * the shared simulation on every peer, so nobody is left on 4:3 with less of
 * the pitch in view. The HUD layout is NOT shared: issd.enhancement.hud is a
 * host-only feature (src/issd_hud.c), each player's own, presentation only.
 * Lobby and LAN rooms publish the host's choice;
 * a direct session uses each player's own and refuses peers that differ
 * (the profile identity includes the view).
 *
 * Qualification. Frontend netplay refuses to start unless the title
 * registers a catalog of host profiles it has qualified (docs:
 * runtime/include/netplay_host_catalog.h). Current policy: one DEVELOPMENT
 * profile, offered only for direct loopback sessions (both --net-bind and
 * --net-peer on 127.0.0.1), so two instances of one build on one machine can
 * play and cross-check digests while determinism is qualified. It does NOT
 * qualify LAN, Direct IP or online-lobby play; add a separate rule (new
 * profile name and qualification record) once two-machine soak tests pass.
 * The qualification bytes are SHA-256 of the record string below; bump the
 * revision and the record whenever the qualified scope changes.
 */
#include "mod_netplay.h"
#include "mod_plugins.h"
#include "netplay_host_catalog.h"

#include <stddef.h>

#define ISSD_WS_PACKAGE "issd.enhancement.widescreen"
#define ISSD_WS_FEATURE "widescreen"
#define ISSD_MATCH_PLUGIN "issd.match"

/* SHA-256("ISSDRecomp SLES-00511 netplay qualification: issd.loopback-dev r3
 *          (same-build direct loopback only; x64 enhanced backend; portable,
 *          no SIMD requirement; title profile issd-match-2, host-chosen
 *          4:3/16:9 view, wrapped screen wipe)")
 * The record is hashed as one line: the parts above joined by single spaces.
 * PORTABLE: SDL2 builds cannot report CPU features (the detector is the SDL3
 * adapter), and only portable rules are offered when features are unknown. */
static const PSXHostProfileRule k_issd_rules[] = {
    {
        "issd.loopback-dev", /* profile */
        3u,                  /* revision */
        1u,                  /* priority */
        PSX_HOST_PROFILE_PORTABLE | PSX_HOST_PROFILE_DIRECT_LOOPBACK,
        1u, /* implementation_count */
        {0xfe, 0x04, 0x73, 0xd9, 0x03, 0xe0, 0x3b, 0xa7, 0x39, 0x65, 0xab,
         0x30, 0x31, 0xab, 0x9b, 0x91, 0x1f, 0xc1, 0xbe, 0x6f, 0x62, 0x73,
         0x97, 0x1d, 0xe2, 0xf4, 0x9b, 0x88, 0xee, 0x9e, 0xf8, 0x35},
        {{PSX_HOST_BACKEND_ENHANCED, 1u << PSX_HOST_ARCH_X64, 0}},
    },
};

static int issd_host_profiles(const PSXModNetplayHostStartup *startup,
                              PSXHostProfileCatalog *out)
{
    if (!startup || !out)
        return 0;
    out->rules = k_issd_rules;
    out->count = (uint32_t)(sizeof k_issd_rules / sizeof k_issd_rules[0]);
    return 1;
}

/* The profile's own plugin: the match itself is the stock game, so it only
 * anchors the profile (and carries the widescreen feature's options). */
static void issd_match_activate(void) {}

static const PSXModNetplayProfile k_issd_match = {
    .plugin_id = ISSD_MATCH_PLUGIN,
    /* Bump when the shared simulation contract changes (the widescreen
     * renderer or anything else that writes guest memory). */
    .compatibility_id = "issd-match-2",
    .rollback_supported = 1,
    .savestates_supported = 1,
    .fixed_aspect_mask = 3u, /* 4:3 and 16:9 */
    .widescreen_plugin_id = "issd.widescreen",
    .settings_package_id = ISSD_WS_PACKAGE,
    .settings_feature_id = ISSD_WS_FEATURE,
    .host_profiles = issd_host_profiles,
    .aspect_follows_settings_feature = 1,
};

PSX_MOD_CONSTRUCTOR(issd_register_netplay_policy)
{
    (void)psx_mod_register_activation_plugin(ISSD_MATCH_PLUGIN, issd_match_activate);
    if (!psx_mod_register_netplay_profile(&k_issd_match)) {
        /* Without the profile, keep plain (vanilla, 4:3) netplay working. */
        (void)psx_mod_register_vanilla_host_profiles(issd_host_profiles);
    }
}
