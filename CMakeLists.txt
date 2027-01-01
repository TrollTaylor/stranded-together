cmake_minimum_required(VERSION 3.20)
project(stranded_together VERSION 1.5.3 LANGUAGES C CXX)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
enable_testing()

# Build id both players' links compare (HELLO build field, 16 bytes max).
set(ST_BUILD_ID "${PROJECT_VERSION}")
find_package(Git QUIET)
if(GIT_FOUND)
  execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --short=7 HEAD WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
                  OUTPUT_VARIABLE _st_git OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE _st_git_rc)
  if(_st_git_rc EQUAL 0 AND _st_git MATCHES "^[0-9a-f]+$")
    set(ST_BUILD_ID "${PROJECT_VERSION}+${_st_git}")
    # Tracked files changed (at configure time): a "-xx" suffix, so a development build never passes the
    # HELLO build check against the release made from the same commit (tools/release.ps1 needs a
    # clean tree, so releases never carry it). Re-evaluated whenever CMake re-configures.
    execute_process(COMMAND "${GIT_EXECUTABLE}" status --porcelain --untracked-files=no WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
                    OUTPUT_VARIABLE _st_dirty OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE _st_dirty_rc)
    if(_st_dirty_rc EQUAL 0 AND NOT _st_dirty STREQUAL "")
      # The suffix is "-" and two hex digits of a hash of the files that define the wire (line endings
      # normalised), so two development builds with different frames (a version bump of STC1, ...) also
      # fail the check instead of silently dropping each other's frames; editing one of them re-runs
      # this configure step. The commit is shortened when needed to stay within the 16 bytes.
      # (v0.21: also the shared-vehicle frames, the ride messages and STH1: a new DRIVE flag or ride
      # REQUEST reason passed HELLO between two dirty builds of one commit and then every such frame was dropped)
      set(_st_wire_files native/mod/pose_wire.hpp native/mod/pose_wire.cpp native/include/stcoop/link_protocol.hpp
                         native/net/link_protocol.cpp native/mod/save_xfer.hpp native/mod/save_xfer.cpp
                         native/mod/vehicle_wire.hpp native/mod/vehicle_wire.cpp native/mod/ride_wire.hpp native/mod/ride_wire.cpp
                         native/mod/tackle_rules.hpp native/mod/tackle_rules.cpp native/mod/world_wire.hpp native/mod/world_wire.cpp
                         native/mod/world_rules.hpp native/mod/texture_wire.hpp native/mod/texture_wire.cpp
                         native/mod/face_rules.hpp native/mod/shot_wire.hpp native/mod/shot_wire.cpp
                         native/mod/enemy_wire.hpp native/mod/enemy_wire.cpp native/mod/scene_rules.hpp native/mod/boss_rules.hpp
                         native/mod/fun_table.hpp native/mod/fun_table.cpp native/mod/fun_rules.hpp native/mod/player_roster.hpp)
      set(_st_wire_text "")
      foreach(_f IN LISTS _st_wire_files)
        file(READ "${CMAKE_CURRENT_SOURCE_DIR}/${_f}" _t)
        string(REPLACE "\r\n" "\n" _t "${_t}")
        string(APPEND _st_wire_text "${_f}\n${_t}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${_f}")
      endforeach()
      string(SHA256 _st_wire_hash "${_st_wire_text}")
      string(SUBSTRING "${_st_wire_hash}" 0 2 _st_wire_hash)
      string(LENGTH "${PROJECT_VERSION}" _st_vlen)
      math(EXPR _st_glen "16 - ${_st_vlen} - 1 - 3")
      if(_st_glen GREATER 7)
        set(_st_glen 7)
      endif()
      if(_st_glen LESS 4)
        set(_st_glen 4)
      endif()
      string(SUBSTRING "${_st_git}" 0 ${_st_glen} _st_git_short)
      set(ST_BUILD_ID "${PROJECT_VERSION}+${_st_git_short}-${_st_wire_hash}")
    endif()
  endif()
endif()
message(STATUS "stranded-together build id ${ST_BUILD_ID}")

set(ST_WARNINGS /W4 /WX /utf-8 /permissive-)

# ---- MinHook (BSD-2-Clause, third_party/minhook)
add_library(st_minhook STATIC
  third_party/minhook/src/buffer.c
  third_party/minhook/src/hook.c
  third_party/minhook/src/trampoline.c
  third_party/minhook/src/hde/hde64.c)
target_include_directories(st_minhook PUBLIC third_party/minhook/include)

# ---- Network layer: ported from Diamond Dogs Together (game-agnostic link v2 + Steam P2P)
add_library(st_net STATIC
  native/net/import_table.cpp
  native/net/link_crypto.cpp
  native/net/link_protocol.cpp
  native/net/link_seal.cpp
  native/net/link_session.cpp
  native/net/pose_interp.cpp
  native/net/steam_join_code.cpp
  native/net/steam_link_harness.cpp
  native/net/steam_net_callbacks.cpp
  native/net/steam_net_dispatch.cpp
  native/net/steam_net_gates.cpp
  native/net/steam_transport.cpp
  native/net/udp_transport.cpp
  native/net/win_import_patch.cpp)
target_include_directories(st_net PUBLIC native/include)

target_compile_options(st_net PRIVATE ${ST_WARNINGS})
target_link_libraries(st_net PUBLIC ws2_32 bcrypt)

# ---- Dear ImGui for the in-game debug menu: core + DX12 backend (third_party/imgui,
# v1.92.6). Own build (not the launcher's st_imgui): IM_ASSERT never aborts the game
# (native/mod/overlay/overlay_imconfig.h).
add_library(st_mod_imgui STATIC
  third_party/imgui/imgui.cpp
  third_party/imgui/imgui_draw.cpp
  third_party/imgui/imgui_tables.cpp
  third_party/imgui/imgui_widgets.cpp
  third_party/imgui/backends/imgui_impl_dx12.cpp)
target_include_directories(st_mod_imgui PUBLIC third_party/imgui third_party/imgui/backends native/mod/overlay)
target_compile_definitions(st_mod_imgui PUBLIC "IMGUI_USER_CONFIG=\"overlay_imconfig.h\"")
target_compile_options(st_mod_imgui PRIVATE /utf-8)
target_link_libraries(st_mod_imgui PUBLIC dxgi d3dcompiler)

# Overlay + debug-menu sources shared by the mod and the overlay harness.
set(ST_OVERLAY_SOURCES
  native/mod/overlay/overlay.cpp
  native/mod/overlay/overlay_input.cpp
  native/mod/overlay/mouse_lock.cpp
  native/mod/overlay/overlay_keys.cpp
  native/mod/overlay/overlay_menu.cpp
  native/mod/overlay/overlay_positions.cpp
  native/mod/overlay/overlay_renderer.cpp
  native/mod/overlay/overlay_tags.cpp
  native/mod/overlay/overlay_font.cpp
  native/mod/overlay/split_window.cpp
  native/mod/game_font.cpp
  native/mod/game_font_raster.cpp)

# ---- The mod: winhttp.dll proxy loaded by ds.exe from the game folder
if(MSVC)
  enable_language(ASM_MASM)
endif()

add_library(st_mod SHARED
  native/mod/dllmain.cpp
  native/mod/winhttp_proxy.cpp
  native/mod/winhttp_proxy_x64.asm
  native/mod/log.cpp
  native/mod/config.cpp
  native/mod/game_api.cpp
  native/mod/steam_owner.cpp
  native/mod/steam_stats.cpp
  native/mod/link.cpp
  native/mod/pose_wire.cpp
  native/mod/player_sync.cpp
  native/mod/partner_source.cpp
  native/mod/status.cpp
  native/mod/debug_actions.cpp
  native/mod/game_actions.cpp
  native/mod/partner_holo.cpp
  native/mod/holo_catalog.cpp
  native/mod/anim_census.cpp
  native/mod/actor_census.cpp
  native/mod/enemy_census.cpp
  native/mod/boss_probe.cpp
  native/mod/boss_sync.cpp
  native/mod/boss_buff.cpp
  native/mod/boss_share.cpp
  native/mod/boss_watch.cpp
  native/mod/boss_puppet.cpp
  native/mod/body_table.cpp
  native/mod/body_choice.cpp
  native/mod/real_body.cpp
  native/mod/face_sync.cpp
  native/mod/partner_outfit.cpp
  native/mod/suit_colour.cpp
  native/mod/fragile_textures.cpp
  native/mod/texture_looks.cpp
  native/mod/texture_wire.cpp
  native/mod/texture_share.cpp
  native/mod/nametags.cpp
  native/mod/partner_collision.cpp
  native/mod/partner_gear.cpp
  native/mod/hood_fold.cpp
  native/mod/held_items.cpp
  native/mod/bag_model.cpp
  native/mod/gear_look.cpp
  native/mod/menu_figure.cpp
  native/mod/wardrobe.cpp
  native/mod/audio_probe.cpp
  native/mod/self_voice.cpp
  native/mod/partner_voice.cpp
  native/mod/partner_sound.cpp
  native/mod/vehicle_sync.cpp
  native/mod/vehicle_wire.cpp
  native/mod/vehicle_share.cpp
  native/mod/world_wire.cpp
  native/mod/world_share.cpp
  native/mod/online_gate.cpp
  native/mod/vehicle_drive.cpp
  native/mod/ride_wire.cpp
  native/mod/ride_together.cpp
  native/mod/ride_camera.cpp
  native/mod/save_guard.cpp
  native/mod/tackle_rules.cpp
  native/mod/partner_tackle.cpp
  native/mod/sam_damage.cpp
  native/mod/shot_wire.cpp
  native/mod/shot_sync.cpp
  native/mod/enemy_sync.cpp
  native/mod/enemy_combat.cpp
  native/mod/enemy_l1_probe.cpp
  native/mod/bt_sync.cpp
  native/mod/bt_world.cpp
  native/mod/bt_probe_r31.cpp
  native/mod/bt_markers.cpp
  native/mod/bt_wx.cpp
  native/mod/bt_hunt.cpp
  native/mod/bt_tar.cpp
  native/mod/bt_mirror.cpp
  native/mod/bt_void.cpp
  native/mod/bt_catcher.cpp
  native/mod/bt_extra.cpp
  native/mod/bt_sense.cpp
  native/mod/bt_clock.cpp
  native/mod/bt_catlink.cpp
  native/mod/bt_catpuppet.cpp
  native/mod/enemy_sense_hooks.cpp
  native/mod/odradek_sync.cpp
  native/mod/enemy_target.cpp
  native/mod/truck_v3.cpp
  native/mod/entity_remove_hook.cpp
  native/mod/enemy_phit.cpp
  native/mod/seh_guard.cpp
  native/mod/seq_null_clip.cpp
  native/mod/gpu_report.cpp
  native/mod/crash_dump.cpp
  native/mod/steam_selftest.cpp
  native/mod/steam_lobby.cpp
  native/mod/visit.cpp
  native/mod/enemy_wire.cpp
  native/mod/npc_damage.cpp
  native/mod/save_xfer.cpp
  native/mod/save_xfer_io.cpp
  native/mod/coop_session.cpp
  native/mod/title_wait.cpp
  native/mod/newgame_together.cpp
  native/mod/dev_tools.cpp
  native/mod/quickstart.cpp
  native/mod/story_state.cpp
  native/mod/story_jump.cpp
  native/mod/story_lock.cpp
  native/mod/mission_watch.cpp
  native/mod/native_ui.cpp
  native/mod/scene_sync.cpp
  native/mod/order_relay.cpp
  native/mod/cargo_strip.cpp
  native/mod/guest_kit.cpp
  native/mod/guest_cosmetics.cpp
  native/mod/guest_state.cpp
  native/mod/res_ledger.cpp
  native/mod/bb_state.cpp
  native/mod/partner_map.cpp
  native/mod/ping_relay.cpp
  native/mod/hey_relay.cpp
  native/mod/like_relay.cpp
  native/mod/partner_look.cpp
  native/mod/settings_match.cpp
  native/mod/npc_double.cpp
  native/mod/steam_invite.cpp
  native/mod/throw_sync.cpp
  native/mod/war_gimmicks.cpp
  native/mod/section_content.cpp
  native/mod/world_cargo.cpp
  native/mod/handover.cpp
  native/mod/delivery.cpp
  native/mod/delivery_route.cpp
  native/mod/store_guard.cpp
  native/mod/vehicle_cargo.cpp
  native/mod/mule_theft.cpp
  native/mod/bot_share.cpp
  native/mod/carrier_share.cpp
  native/mod/actor_index.cpp
  native/mod/perf_cost.cpp
  native/mod/vehicle_battery.cpp
  native/mod/garage_share.cpp
  native/mod/far_apart.cpp
  native/mod/order_timers.cpp
  native/mod/sub_relay.cpp
  native/mod/cut_follow.cpp
  native/mod/cut_mirror.cpp
  native/mod/movie_follow.cpp
  native/mod/move_fade.cpp
  native/mod/friendly_fire.cpp
  native/mod/fun_table.cpp
  native/mod/fun.cpp
  native/mod/fun_modes.cpp
  native/mod/tether.cpp
  native/mod/rope_view.cpp
  native/mod/player_roster.cpp
  native/mod/extra_gear.cpp
  native/mod/split_pads.cpp
  native/mod/split_audio.cpp
  native/mod/cut_diff.cpp
  native/mod/automation.cpp

  native/mod/sandbox.cpp
  ${ST_OVERLAY_SOURCES})
set_target_properties(st_mod PROPERTIES OUTPUT_NAME winhttp PREFIX "")
target_include_directories(st_mod PRIVATE native/mod)
target_compile_definitions(st_mod PRIVATE "$<$<COMPILE_LANGUAGE:C,CXX>:ST_BUILD_ID=\"${ST_BUILD_ID}\";UNICODE;_UNICODE;_CRT_SECURE_NO_WARNINGS>")
target_compile_options(st_mod PRIVATE "$<$<COMPILE_LANGUAGE:C,CXX>:${ST_WARNINGS}>")
target_link_libraries(st_mod PRIVATE st_net st_minhook user32 st_mod_imgui st_textures delayimp)
# The proxy emits its own winhttp.lib; never link the SDK one into the mod.
# Graphics DLLs load only when the debug menu is used (the game delay-loads them too).
target_link_options(st_mod PRIVATE /DELAYLOAD:dxgi.dll /DELAYLOAD:d3dcompiler_47.dll /DELAYLOAD:windowscodecs.dll /DELAYLOAD:ole32.dll
                    /DELAYLOAD:bcrypt.dll)
# A map file (winhttp.map next to the DLL) so a '[seh] ... from' caller rva resolves to a function (round 27 run 2).
target_link_options(st_mod PRIVATE /MAP)

# ---- Debug menu checks (no game, no GPU): action queue/registry, log ring,
# saved-position parsing, key names. tests/overlay_sync_stubs.cpp stands in for
# player_sync's debug accessors.
add_executable(st_overlay_tests tests/overlay_tests.cpp tests/overlay_sync_stubs.cpp
               native/mod/debug_actions.cpp native/mod/log.cpp
               native/mod/overlay/overlay_keys.cpp native/mod/overlay/overlay_positions.cpp native/mod/overlay/mouse_lock.cpp)
target_include_directories(st_overlay_tests PRIVATE native/mod native/mod/overlay native/include third_party/imgui)
target_compile_definitions(st_overlay_tests PRIVATE "IMGUI_USER_CONFIG=\"overlay_imconfig.h\"" UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
target_compile_options(st_overlay_tests PRIVATE ${ST_WARNINGS})
add_test(NAME st_overlay_tests COMMAND st_overlay_tests)

# ---- st_overlay_harness: its own window + D3D12 device + DIRECT queue + flip-model
# swapchain, the SAME overlay hook path as the mod, menu opened programmatically,
# pixel checks, ResizeBuffers (incl. a 10-bit format) and PNG screenshots in the
# build directory. Needs a GPU or WARP (--warp); see docs/debug-menu.md.
add_executable(st_overlay_harness tests/overlay_harness.cpp tests/overlay_sync_stubs.cpp
               native/mod/debug_actions.cpp native/mod/log.cpp ${ST_OVERLAY_SOURCES})
target_include_directories(st_overlay_harness PRIVATE native/mod native/mod/overlay native/include)
target_compile_definitions(st_overlay_harness PRIVATE "ST_BUILD_ID=\"${ST_BUILD_ID}\"" UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
target_compile_options(st_overlay_harness PRIVATE ${ST_WARNINGS})
target_link_libraries(st_overlay_harness PRIVATE st_minhook st_mod_imgui d3d12 user32 windowscodecs ole32 bcrypt)
add_test(NAME st_overlay_harness COMMAND st_overlay_harness --out "${CMAKE_CURRENT_BINARY_DIR}")

# ---- Pure tests (no game needed)
add_executable(st_net_tests tests/net_tests.cpp native/mod/pose_wire.cpp native/mod/body_table.cpp native/mod/body_choice.cpp
               native/mod/game_font.cpp)
target_include_directories(st_net_tests PRIVATE native/mod)
target_link_libraries(st_net_tests PRIVATE st_net)
target_compile_options(st_net_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_net_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_net_tests COMMAND st_net_tests)

# ---- The host-held save's transfer (STX1, native/mod/save_xfer.*): the wire, the sender and receiver state
# machines, SHA-256, checkpoint.dat validation, the link's burst cap, and the read-only reader / sandbox writer on
# temporary folders (never a real save).
add_executable(st_save_xfer_tests tests/save_xfer_tests.cpp native/mod/save_xfer.cpp native/mod/save_xfer_io.cpp)
target_include_directories(st_save_xfer_tests PRIVATE native/mod native/include)
target_compile_options(st_save_xfer_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_save_xfer_tests PRIVATE _CRT_SECURE_NO_WARNINGS UNICODE _UNICODE)
add_test(NAME st_save_xfer_tests COMMAND st_save_xfer_tests)

# ---- The real shared vehicles' pure part (SVM1 on link channel 3, native/mod/vehicle_wire.*): every message's strict
# decoder, the snapshot's chunking and reassembly, the spawn request flags, the gate, the binding and the host's rules.
add_executable(st_vehicle_wire_tests tests/vehicle_wire_tests.cpp native/mod/vehicle_wire.cpp)
target_include_directories(st_vehicle_wire_tests PRIVATE native/mod)
target_compile_options(st_vehicle_wire_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_vehicle_wire_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_vehicle_wire_tests COMMAND st_vehicle_wire_tests)

# ---- Riding together's pure part (STQ1 inside SVM1 type 48 on link channel 3, native/mod/ride_wire.*): the message's strict
# decoder, the seats, boarding, the driver's answer, the forced exits, the detectors and the exit placement.
add_executable(st_ride_wire_tests tests/ride_wire_tests.cpp native/mod/ride_wire.cpp native/mod/vehicle_wire.cpp)
target_include_directories(st_ride_wire_tests PRIVATE native/mod)
target_compile_options(st_ride_wire_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_ride_wire_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_ride_wire_tests COMMAND st_ride_wire_tests)

# ---- Vehicle hits' pure part (native/mod/tackle_rules.*): the path per kind, the gate, the sphere, the hit filter, the damage
# cap, the rate limit, the STH1 hit event on channel 3 and the partner capsule's vehicle rules.
add_executable(st_tackle_rules_tests tests/tackle_rules_tests.cpp native/mod/tackle_rules.cpp native/mod/vehicle_wire.cpp)
target_include_directories(st_tackle_rules_tests PRIVATE native/mod)
target_compile_options(st_tackle_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_tackle_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_tackle_rules_tests COMMAND st_tackle_rules_tests)

# ---- Dev tools' pure part (native/mod/dev_rules.hpp): which tool runs in which session (the real-save rule), the vehicle
# kinds and variants, the weather presets, the place labels.
add_executable(st_dev_rules_tests tests/dev_rules_tests.cpp)
target_include_directories(st_dev_rules_tests PRIVATE native/mod)
target_compile_options(st_dev_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_dev_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_dev_rules_tests COMMAND st_dev_rules_tests)

# ---- Dev give's pure part (native/mod/give_rules.hpp): the baggage the dev tools may give, the groups, the refusals, the
# weight budget, the session.ini values.
add_executable(st_give_rules_tests tests/give_rules_tests.cpp)
target_include_directories(st_give_rules_tests PRIVATE native/mod)
target_compile_options(st_give_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_give_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_give_rules_tests COMMAND st_give_rules_tests)

# ---- Dev cargo's pure part (native/mod/dev_cargo_rules.hpp; roadmap G27): the delivery cargo the dev tools may create on
# Sam, the refusals, the budget, the drop / pick-up choice.
add_executable(st_dev_cargo_rules_tests tests/dev_cargo_rules_tests.cpp)
target_include_directories(st_dev_cargo_rules_tests PRIVATE native/mod)
target_compile_options(st_dev_cargo_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_dev_cargo_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_dev_cargo_rules_tests COMMAND st_dev_cargo_rules_tests)

# ---- Story tools' pure part (native/mod/story_rules.hpp): the episodes, the episode hash (CRC-32C as the game's crc32
# instruction), the mission states, the summary line, the story-point load rule, the [Slot] text of a save.
add_executable(st_story_rules_tests tests/story_rules_tests.cpp)
target_include_directories(st_story_rules_tests PRIVATE native/mod)
target_compile_options(st_story_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_story_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_story_rules_tests COMMAND st_story_rules_tests)

# ---- Round 39 (M5 G40): the host's orders relay's pure part (native/mod/order_rules.hpp): the ORD1 codec, the summary fold,
# the change test, the send / stale timing, the log and panel lines, the localized text decode.
add_executable(st_order_rules_tests tests/order_rules_tests.cpp)
target_include_directories(st_order_rules_tests PRIVATE native/mod)
target_compile_options(st_order_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_order_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_order_rules_tests COMMAND st_order_rules_tests)

# ---- Round 39 (M5 G48): the subtitle relay's pure part (native/mod/sub_rules.hpp): the SUB1 codec (strict), the text cut, the
# guest's decision, the host's relay rule and rate, the duplicate book, the text slot pick, the lines on her screen.
add_executable(st_sub_rules_tests tests/sub_rules_tests.cpp)
target_include_directories(st_sub_rules_tests PRIVATE native/mod)
target_compile_options(st_sub_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_sub_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_sub_rules_tests COMMAND st_sub_rules_tests)

# ---- Round 39 (M5 G45): the mission steps' pure part (native/mod/mission_rules.hpp): the node table, the log cadence, the
# guest's hold decision and the divergence test, the settle window, the banner.
add_executable(st_mission_rules_tests tests/mission_rules_tests.cpp)
target_include_directories(st_mission_rules_tests PRIVATE native/mod)
target_compile_options(st_mission_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_mission_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_mission_rules_tests COMMAND st_mission_rules_tests)

# ---- Round 40 (native UI): the info log notices' pure part (native/mod/native_ui_rules.hpp): the items, the format argument and
# ring layout, the UTF-8 to UTF-16 text, the line key, the limiter (duplicates, burst, gap) and the queue's staleness.
add_executable(st_native_ui_rules_tests tests/native_ui_rules_tests.cpp)
target_include_directories(st_native_ui_rules_tests PRIVATE native/mod)
target_compile_options(st_native_ui_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_native_ui_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_native_ui_rules_tests COMMAND st_native_ui_rules_tests)

# ---- Round 40 (native UI): the co-op notices as info-log events (native/mod/notice_rules.hpp): the event channel (one post a
# situation, the repost window, the end line), the stable texts, the boss health steps and the hold-to-accept gate.
add_executable(st_notice_rules_tests tests/notice_rules_tests.cpp)
target_include_directories(st_notice_rules_tests PRIVATE native/mod)
target_compile_options(st_notice_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_notice_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_notice_rules_tests COMMAND st_notice_rules_tests)

# ---- Self view follow mode 4's pure part (native/mod/self_predict.hpp): the step / copy decision, the seated step, the
# consistency gate on a seat snap, the dt scale, the rotation power.
add_executable(st_self_predict_tests tests/self_predict_tests.cpp)
target_include_directories(st_self_predict_tests PRIVATE native/mod)
target_compile_options(st_self_predict_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_self_predict_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_self_predict_tests COMMAND st_self_predict_tests)

# ---- The carried passenger's seated idle pose, the pure part (native/mod/ride_pose_math.hpp): quaternions and joint rows,
# the frame alignment, the two-bone arm IK that rests the hands on the thighs.
add_executable(st_ride_pose_tests tests/ride_pose_tests.cpp)
target_include_directories(st_ride_pose_tests PRIVATE native/mod)
target_compile_options(st_ride_pose_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_ride_pose_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_ride_pose_tests COMMAND st_ride_pose_tests)

# ---- Gear props' one-frame extrapolation of the tick's placement, the pure part (native/mod/gear_extrap.hpp): the body frame,
# the history and its key, constant velocity and turn, the gates.
add_executable(st_gear_extrap_tests tests/gear_extrap_tests.cpp)
target_include_directories(st_gear_extrap_tests PRIVATE native/mod)
target_compile_options(st_gear_extrap_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_gear_extrap_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_gear_extrap_tests COMMAND st_gear_extrap_tests)

# ---- Gear that wears out, the pure part (native/mod/gear_wear.hpp): the durability's percent and log steps, the rain cover's
# resource (docs/real-partner-body.md section 28).
add_executable(st_gear_wear_tests tests/gear_wear_tests.cpp)
target_include_directories(st_gear_wear_tests PRIVATE native/mod)
target_compile_options(st_gear_wear_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_gear_wear_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_gear_wear_tests COMMAND st_gear_wear_tests)

# ---- Gear kept across loads and the private room, the pure part (native/mod/gear_keep.hpp): the BB pod under the self view
# (the game's rule, its cross-check, the fallback) and what the private room took (docs/real-partner-body.md section 35).
add_executable(st_gear_keep_tests tests/gear_keep_tests.cpp)
target_include_directories(st_gear_keep_tests PRIVATE native/mod)
target_compile_options(st_gear_keep_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_gear_keep_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_gear_keep_tests COMMAND st_gear_keep_tests)

# ---- The partner's Odradek, the pure part (native/mod/gear_odra.hpp): the part an STC1 odradek item names, the sender's presence
# rule and hold, the anchor joint, the HLP_Odradek comparison (docs/real-partner-body.md section 12.9).
add_executable(st_gear_odra_tests tests/gear_odra_tests.cpp)
target_include_directories(st_gear_odra_tests PRIVATE native/mod)
target_compile_options(st_gear_odra_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_gear_odra_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_gear_odra_tests COMMAND st_gear_odra_tests)

# ---- Per-body fit rows (native/mod/body_fit.hpp): head offsets, head cover, the Odradek anchor, hood and boots per character body,
# with defaults derived from body_table.cpp (docs/real-partner-body.md section 46).
add_executable(st_body_fit_tests tests/body_fit_tests.cpp native/mod/body_table.cpp)
target_include_directories(st_body_fit_tests PRIVATE native/mod)
target_compile_options(st_body_fit_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_body_fit_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_body_fit_tests COMMAND st_body_fit_tests)

# ---- The partner's Odradek animates, the pure part (native/mod/odra_pose_rules.hpp, round 29 O2): the skeletons, the sender's gate
# and schedule, the routing, the playback bracket and stale rule, the arm's FK, the body on its tip, the FK check (section 12.10).
add_executable(st_odra_pose_tests tests/odra_pose_tests.cpp)
target_include_directories(st_odra_pose_tests PRIVATE native/mod)
target_compile_options(st_odra_pose_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_odra_pose_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_odra_pose_tests COMMAND st_odra_pose_tests)

# ---- Fragile's boots, the pure part (native/mod/boots_look.hpp): the style, the boots' ArtParts bits (settled, worn, her own
# boots), the boot type -> folder, Worn / Gold / Silver and the look keys (docs/real-partner-body.md section 30).
add_executable(st_boots_look_tests tests/boots_look_tests.cpp)
target_include_directories(st_boots_look_tests PRIVATE native/mod)
target_compile_options(st_boots_look_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_boots_look_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_boots_look_tests COMMAND st_boots_look_tests)

# ---- The self view in the private room, the pure part (native/mod/room_outfit_rules.hpp): room_outfit, Sam's body variant
# -> her look, when her body may change, the clothes-change window (docs/real-partner-body.md section 34).
add_executable(st_room_outfit_tests tests/room_outfit_tests.cpp)
target_include_directories(st_room_outfit_tests PRIVATE native/mod)
target_compile_options(st_room_outfit_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_room_outfit_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_room_outfit_tests COMMAND st_room_outfit_tests)

# ---- GitHub issue #1, the self view's load rules (native/mod/self_load_rules.hpp): keep a load across a player change, the
# stall detector, the load-failure count and the new-world reset (docs/real-partner-body.md section 8.3).
add_executable(st_self_load_rules_tests tests/self_load_rules_tests.cpp)
target_include_directories(st_self_load_rules_tests PRIVATE native/mod)
target_compile_options(st_self_load_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_self_load_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_self_load_rules_tests COMMAND st_self_load_rules_tests)

# ---- The cutscene presence, the pure part (native/mod/scene_rules.hpp, round 32 B): the kind from the game state, the SCN1
# codecs, linked, the guest hold, the banner and GUID text.
add_executable(st_scene_rules_tests tests/scene_rules_tests.cpp)
target_include_directories(st_scene_rules_tests PRIVATE native/mod)
target_compile_options(st_scene_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_scene_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_scene_rules_tests COMMAND st_scene_rules_tests)

add_executable(st_cut_mirror_rules_tests tests/cut_mirror_rules_tests.cpp)
target_include_directories(st_cut_mirror_rules_tests PRIVATE native/mod)
target_compile_options(st_cut_mirror_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_cut_mirror_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_cut_mirror_rules_tests COMMAND st_cut_mirror_rules_tests)
# GitHub issue #2 extra D3 (native/mod/movie_follow_rules.hpp): the flashback follow's table, MOVIE, the host's track, the guest's decision, the watch
add_executable(st_movie_follow_rules_tests tests/movie_follow_rules_tests.cpp)
target_include_directories(st_movie_follow_rules_tests PRIVATE native/mod)
target_compile_options(st_movie_follow_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_movie_follow_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_movie_follow_rules_tests COMMAND st_movie_follow_rules_tests)
# Friendly fire (native/mod/ff_rules.hpp): the host's rule over CAPS3, FHIT's wire, the send limiter, the victim's gate
add_executable(st_ff_rules_tests tests/ff_rules_tests.cpp)
target_include_directories(st_ff_rules_tests PRIVATE native/mod)
target_compile_options(st_ff_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_ff_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_ff_rules_tests COMMAND st_ff_rules_tests)
add_executable(st_enemy_census_tests tests/enemy_census_tests.cpp)
target_include_directories(st_enemy_census_tests PRIVATE native/mod)
target_compile_options(st_enemy_census_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_enemy_census_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_enemy_census_tests COMMAND st_enemy_census_tests)
add_executable(st_bt_rules_tests tests/bt_rules_tests.cpp)
target_include_directories(st_bt_rules_tests PRIVATE native/mod)
target_compile_options(st_bt_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_bt_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_bt_rules_tests COMMAND st_bt_rules_tests)
# Round 31: one pure-logic test per BT feature module (tests/bt_<x>_tests.cpp, native/mod/bt_<x>_rules.hpp), so the builders
# never share a test file.
foreach(st_bt_x wx hunt tar mirror void catcher extra)
  add_executable(st_bt_${st_bt_x}_tests tests/bt_${st_bt_x}_tests.cpp)
  target_include_directories(st_bt_${st_bt_x}_tests PRIVATE native/mod)
  target_compile_options(st_bt_${st_bt_x}_tests PRIVATE ${ST_WARNINGS})
  target_compile_definitions(st_bt_${st_bt_x}_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
  add_test(NAME st_bt_${st_bt_x}_tests COMMAND st_bt_${st_bt_x}_tests)
endforeach()

# ---- Shots, the pure part (native/mod/shot_wire.*): the SFX1 / SEH1 codecs, the record flag byte, the replay set, the dedupe,
# the hand anchor, the play gate, pulls, the rate cap (docs/enemy-sync.md P3a).
add_executable(st_shot_wire_tests tests/shot_wire_tests.cpp native/mod/shot_wire.cpp)
target_include_directories(st_shot_wire_tests PRIVATE native/mod)
target_compile_options(st_shot_wire_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_shot_wire_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_shot_wire_tests COMMAND st_shot_wire_tests)

# ---- Enemy sync P1a, the pure part (native/mod/enemy_wire.*, enemy_rules.hpp; docs/enemy-sync.md 8): the SEN1 / SEP1 codecs and
# the enemy SFX1 frame; the schedule, pose slots, interpolation, band, entry, lease, the entity set, the damage policy.
add_executable(st_enemy_wire_tests tests/enemy_wire_tests.cpp native/mod/enemy_wire.cpp native/mod/pose_wire.cpp native/mod/shot_wire.cpp)
target_include_directories(st_enemy_wire_tests PRIVATE native/mod)
target_compile_options(st_enemy_wire_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_enemy_wire_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_enemy_wire_tests COMMAND st_enemy_wire_tests)
add_executable(st_enemy_rules_tests tests/enemy_rules_tests.cpp)
target_include_directories(st_enemy_rules_tests PRIVATE native/mod)
target_compile_options(st_enemy_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_enemy_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_enemy_rules_tests COMMAND st_enemy_rules_tests)
add_executable(st_boss_rules_tests tests/boss_rules_tests.cpp)
target_include_directories(st_boss_rules_tests PRIVATE native/mod)
target_compile_options(st_boss_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_boss_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_boss_rules_tests COMMAND st_boss_rules_tests)
add_executable(st_boss_share_rules_tests tests/boss_share_rules_tests.cpp)
target_include_directories(st_boss_share_rules_tests PRIVATE native/mod)
target_compile_options(st_boss_share_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_boss_share_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_boss_share_rules_tests COMMAND st_boss_share_rules_tests)
# Round 35: the puppet Higgs' probe 1 (native/mod/boss_puppet_rules.hpp)
add_executable(st_boss_puppet_rules_tests tests/boss_puppet_rules_tests.cpp)
target_include_directories(st_boss_puppet_rules_tests PRIVATE native/mod native/include)
target_compile_options(st_boss_puppet_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_boss_puppet_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_boss_puppet_rules_tests COMMAND st_boss_puppet_rules_tests)
# M1 G03: the guest's Steam achievements / stats guard (native/mod/steam_stats_rules.hpp)
add_executable(st_steam_stats_rules_tests tests/steam_stats_rules_tests.cpp)
target_include_directories(st_steam_stats_rules_tests PRIVATE native/mod)
target_compile_options(st_steam_stats_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_steam_stats_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_steam_stats_rules_tests COMMAND st_steam_stats_rules_tests)

# Round 35 S0: the guest's safety in the sections and dev_goto's ground check (native/mod/rescue_rules.hpp)
add_executable(st_rescue_rules_tests tests/rescue_rules_tests.cpp)
target_include_directories(st_rescue_rules_tests PRIVATE native/mod)
target_compile_options(st_rescue_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_rescue_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_rescue_rules_tests COMMAND st_rescue_rules_tests)
add_executable(st_vehicle_truck_rules_tests tests/vehicle_truck_rules_tests.cpp)
target_include_directories(st_vehicle_truck_rules_tests PRIVATE native/mod)
target_compile_options(st_vehicle_truck_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_vehicle_truck_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_vehicle_truck_rules_tests COMMAND st_vehicle_truck_rules_tests)
add_executable(st_truck_v3_rules_tests tests/truck_v3_rules_tests.cpp)
target_include_directories(st_truck_v3_rules_tests PRIVATE native/mod)
target_compile_options(st_truck_v3_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_truck_v3_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_truck_v3_rules_tests COMMAND st_truck_v3_rules_tests)
add_executable(st_enemy_probe_rules_tests tests/enemy_probe_rules_tests.cpp)
target_include_directories(st_enemy_probe_rules_tests PRIVATE native/mod native/include)
target_compile_options(st_enemy_probe_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_enemy_probe_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_enemy_probe_rules_tests COMMAND st_enemy_probe_rules_tests)

# ---- Round 27 M1 (enemy_l1_rules.hpp): the L1 probe's attribution, trackers and decision
add_executable(st_enemy_l1_rules_tests tests/enemy_l1_rules_tests.cpp)
target_include_directories(st_enemy_l1_rules_tests PRIVATE native/mod)
target_compile_options(st_enemy_l1_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_enemy_l1_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_enemy_l1_rules_tests COMMAND st_enemy_l1_rules_tests)
add_executable(st_odra_rules_tests tests/odra_rules_tests.cpp)
target_include_directories(st_odra_rules_tests PRIVATE native/mod)
target_compile_options(st_odra_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_odra_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_odra_rules_tests COMMAND st_odra_rules_tests)
add_executable(st_enemy_target_rules_tests tests/enemy_target_rules_tests.cpp)
target_include_directories(st_enemy_target_rules_tests PRIVATE native/mod)
target_compile_options(st_enemy_target_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_enemy_target_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_enemy_target_rules_tests COMMAND st_enemy_target_rules_tests)
add_executable(st_enemy_phit_rules_tests tests/enemy_phit_rules_tests.cpp)
target_include_directories(st_enemy_phit_rules_tests PRIVATE native/mod)
target_compile_options(st_enemy_phit_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_enemy_phit_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_enemy_phit_rules_tests COMMAND st_enemy_phit_rules_tests)

# ---- Fragile's face (face_rules.hpp): the wire ids of Sam's facial clips, the manager's choice, when a face gets a clip
add_executable(st_face_rules_tests tests/face_rules_tests.cpp)
target_include_directories(st_face_rules_tests PRIVATE native/mod)
target_compile_options(st_face_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_face_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_face_rules_tests COMMAND st_face_rules_tests)

# ---- Sam's skeletons on Fragile, the pure part (native/mod/exo_parts.hpp): the mesh controller's formula without the self
# view's bit, the skeleton types, the exo carrier's parts plan (docs/real-partner-body.md section 32).
add_executable(st_exo_parts_tests tests/exo_parts_tests.cpp)
target_include_directories(st_exo_parts_tests PRIVATE native/mod)
target_compile_options(st_exo_parts_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_exo_parts_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_exo_parts_tests COMMAND st_exo_parts_tests)

# ---- Held items on the other screen, the pure part (native/mod/held_rules.hpp): which weapon resources become held clones in
# each held_items mode, which component resources a clone keeps, the prop keys (docs/real-partner-body.md section 31).
add_executable(st_held_rules_tests tests/held_rules_tests.cpp)
target_include_directories(st_held_rules_tests PRIVATE native/mod)
target_compile_options(st_held_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_held_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_held_rules_tests COMMAND st_held_rules_tests)

# ---- The carried cargo on the other screen, the pure part (native/mod/cargo_rules.hpp): which carried pieces are sent with
# which model byte (the hip crates as the baggage config's exact model), what the receiver draws (docs/real-partner-body.md
# section 39).
add_executable(st_cargo_rules_tests tests/cargo_rules_tests.cpp)
target_include_directories(st_cargo_rules_tests PRIVATE native/mod)
target_compile_options(st_cargo_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_cargo_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_cargo_rules_tests COMMAND st_cargo_rules_tests)

# ---- The partner on the guest's map, the pure part (native/mod/partner_map_rules.hpp; round 41 M7 G59): who gets the native
# user marker (never the host), the route letter, the 1 Hz add / move / remove decision with its distance hysteresis, the
# game's 'reached' removal and her own removals, the info-log line.
add_executable(st_partner_map_rules_tests tests/partner_map_rules_tests.cpp)
target_include_directories(st_partner_map_rules_tests PRIVATE native/mod)
target_compile_options(st_partner_map_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_partner_map_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_partner_map_rules_tests COMMAND st_partner_map_rules_tests)

# ---- Pings, the pure part (native/mod/ping_rules.hpp; round 41 M7 G60): the PNG1 codec (strict), who shows a ping as a native
# map marker (only the host_save=1 guest) or an info-log line, the new-marker detection with its baselines, the 15 s show with
# its queue, and the info-log text (distance, compass direction).
add_executable(st_ping_rules_tests tests/ping_rules_tests.cpp)
target_include_directories(st_ping_rules_tests PRIVATE native/mod)
target_compile_options(st_ping_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_ping_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_ping_rules_tests COMMAND st_ping_rules_tests)

# ---- The players far apart, the pure part (native/mod/far_rules.hpp; round 41 M7 G61): who is told (the host_save=1 guest), the
# zone (in range / far / another region / undecided) with its hysteresis and hold times, the lines and their repost window.
add_executable(st_far_rules_tests tests/far_rules_tests.cpp)
target_include_directories(st_far_rules_tests PRIVATE native/mod)
target_compile_options(st_far_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_far_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_far_rules_tests COMMAND st_far_rules_tests)

# ---- More than two players, stage 1, the pure part (native/mod/players_rules.hpp): the host's scene messages to every guest, the
# ones a late second guest gets again, when the second partner's body shows. tests/players_rules_tests.cpp.
add_executable(st_players_rules_tests tests/players_rules_tests.cpp)
target_include_directories(st_players_rules_tests PRIVATE native/mod)
target_compile_options(st_players_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_players_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_players_rules_tests COMMAND st_players_rules_tests)
# ---- The further players' gear (native/mod/extra_gear_rules.hpp): who is drawn with how much, which items, the frame-cost budget.
add_executable(st_extra_gear_rules_tests tests/extra_gear_rules_tests.cpp)
target_include_directories(st_extra_gear_rules_tests PRIVATE native/mod)
target_compile_options(st_extra_gear_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_extra_gear_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_extra_gear_rules_tests COMMAND st_extra_gear_rules_tests)
# ---- The session's players and their order (native/mod/player_roster.hpp). tests/player_roster_tests.cpp.
add_executable(st_player_roster_tests tests/player_roster_tests.cpp)
target_include_directories(st_player_roster_tests PRIVATE native/mod)
target_compile_options(st_player_roster_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_player_roster_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_player_roster_tests COMMAND st_player_roster_tests)

# ---- The Fun modes, the pure parts: the table the launcher shares (native/mod/fun_table.*), the rule, the state frame, the events,
# the gate and shared pain (native/mod/fun_rules.hpp), the rope's pull (tether_rules.hpp) and its curve (rope_rules.hpp).
foreach(_t fun_table fun_rules tether_rules rope_rules)
  add_executable(st_${_t}_tests tests/${_t}_tests.cpp native/mod/fun_table.cpp)
  target_include_directories(st_${_t}_tests PRIVATE native/mod)
  target_compile_options(st_${_t}_tests PRIVATE ${ST_WARNINGS})
  target_compile_definitions(st_${_t}_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
  add_test(NAME st_${_t}_tests COMMAND st_${_t}_tests)
endforeach()

# ---- Split screen, the pure part (native/mod/split_rules.hpp; the launcher's control block in native/include/stcoop).
add_executable(st_split_rules_tests tests/split_rules_tests.cpp)
target_include_directories(st_split_rules_tests PRIVATE native/mod native/include)
target_compile_options(st_split_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_split_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_split_rules_tests COMMAND st_split_rules_tests)

# ---- Friendly visits, the pure part (native/mod/visit_rules.hpp): the lobby keys and the visitor's checks, the spoiler filter, the
# block list, the host's and the visitor's state machines, the end reasons, the visit ruleset, VIS1, the chat code line, the test
# broker's lines. tests/visit_rules_tests.cpp.
add_executable(st_visit_rules_tests tests/visit_rules_tests.cpp)
target_include_directories(st_visit_rules_tests PRIVATE native/mod)
target_compile_options(st_visit_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_visit_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_visit_rules_tests COMMAND st_visit_rules_tests)

# ---- The guest's own kit across loads of the host's save, the pure part (native/mod/kit_rules.hpp; round 42 M8 G62): who
# keeps it (the host_save=1 guest on her sandbox), what counts (allow-listed, not the host's), the snapshot guard, the
# difference (added, surplus consumables removed, the rest kept), the log text.
add_executable(st_kit_rules_tests tests/kit_rules_tests.cpp)
target_include_directories(st_kit_rules_tests PRIVATE native/mod)
target_compile_options(st_kit_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_kit_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_kit_rules_tests COMMAND st_kit_rules_tests)

# ---- The guest's own cosmetics across loads of the host's save, the pure part (native/mod/cosmetics_rules.hpp; GitHub issue
# #29): who keeps them (the host_save=1 guest on her sandbox, any character), the plan (bytes, accessories off before on),
# the snapshot refresh (held fields), the watch (settle, verify rounds, snapshots, a respawn), the file.
add_executable(st_cosmetics_rules_tests tests/cosmetics_rules_tests.cpp)
target_include_directories(st_cosmetics_rules_tests PRIVATE native/mod)
target_compile_options(st_cosmetics_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_cosmetics_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_cosmetics_rules_tests COMMAND st_cosmetics_rules_tests)

# ---- The host pays for what the guest spends, the pure part (native/mod/ledger_rules.hpp; round 42 M8 G63): the gate, the
# LDG1 codec, each spend id once, the clamp at zero, the piece match (never over-debit), the resend rule, the text.
add_executable(st_ledger_rules_tests tests/ledger_rules_tests.cpp)
target_include_directories(st_ledger_rules_tests PRIVATE native/mod)
target_compile_options(st_ledger_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_ledger_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_ledger_rules_tests COMMAND st_ledger_rules_tests)

# ---- The partner's BB state, the pure part (native/mod/bb_rules.hpp; round 42 M8 G64): the gates, the state and its tiers
# (hysteresis), the pod look, the BBS1 codec (strict), the send rule, the text, the watch and the kAgitOnHost gate verdict.
add_executable(st_bb_rules_tests tests/bb_rules_tests.cpp)
target_include_directories(st_bb_rules_tests PRIVATE native/mod)
target_compile_options(st_bb_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_bb_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_bb_rules_tests COMMAND st_bb_rules_tests)

# ---- The Hey relay, the pure part (native/mod/hey_rules.hpp; round 42, the M7 G60 follow-up): the shout situation tables, the
# HEY1 codec (strict), the gate, the sender's 2 s gap, the receiver's verdict (duplicate, not Sam, voice_sync, rate) and the clock.
add_executable(st_hey_rules_tests tests/hey_rules_tests.cpp)
target_include_directories(st_hey_rules_tests PRIVATE native/mod)
target_compile_options(st_hey_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_hey_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_hey_rules_tests COMMAND st_hey_rules_tests)

# ---- Crash evidence (round 49, M15 G132 + M2 G13; native/mod/log_rules.hpp): log rotation names and plan, the session header's
# session.ini masking, the codes the game's crash reporter takes, minidump names and the cap; plus crash_dump.cpp's writer for
# real: a guarded access violation through a vectored handler writes a minidump (MDMP) and its text file, the cap holds, and
# log.cpp's start rotation keeps the last run's log.
add_executable(st_log_rules_tests tests/log_rules_tests.cpp native/mod/crash_dump.cpp native/mod/log.cpp)
target_include_directories(st_log_rules_tests PRIVATE native/mod)
target_compile_options(st_log_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_log_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS UNICODE _UNICODE)
add_test(NAME st_log_rules_tests COMMAND st_log_rules_tests)

# ---- The null-clip guard's pure part (native/mod/seq_null_rules.hpp): the pose a sequence animation without its clip gets.
add_executable(st_seq_null_tests tests/seq_null_tests.cpp)
target_include_directories(st_seq_null_tests PRIVATE native/mod)
target_compile_options(st_seq_null_tests PRIVATE ${ST_WARNINGS})
add_test(NAME st_seq_null_tests COMMAND st_seq_null_tests)

# ---- BTs that sense the partner, the pure part (native/mod/bt_sense_rules.hpp; round 46 M12 G103 / G104): the near rule on the
# partner's body, the HGZ codec (strict), the guest's host-only compare, the episode, the marker step and the info-log texts.
add_executable(st_bt_sense_rules_tests tests/bt_sense_rules_tests.cpp)
target_include_directories(st_bt_sense_rules_tests PRIVATE native/mod)
target_compile_options(st_bt_sense_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_bt_sense_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_bt_sense_rules_tests COMMAND st_bt_sense_rules_tests)

# ---- The host's clock of day, the pure part (native/mod/bt_clock_rules.hpp; round 48 M14 G115): WXCLK, the rate and jumps, the
# guest's step (forward / back / hold / stop), the cycle flag and the check.
add_executable(st_bt_clock_rules_tests tests/bt_clock_rules_tests.cpp)
target_include_directories(st_bt_clock_rules_tests PRIVATE native/mod)
target_compile_options(st_bt_clock_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_bt_clock_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_bt_clock_rules_tests COMMAND st_bt_clock_rules_tests)

# ---- The guest's likes shown on the host, the pure part (native/mod/like_rules.hpp; round 48 M14 G123): LIKE (SCN1 type 12), the
# count of her dropped like record, her outbox, the host's once-per-id receiver and pop pacing, the HUD record's layout.
add_executable(st_like_rules_tests tests/like_rules_tests.cpp)
target_include_directories(st_like_rules_tests PRIVATE native/mod)
target_compile_options(st_like_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_like_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_like_rules_tests COMMAND st_like_rules_tests)
# ---- The partner's look, the pure part (native/mod/look_rules.hpp; round 48 M14 G120 / G128): LOOK (SCN1 type 13), the reading's
# message (the skeleton light parts 33 / 39 / 51, the gauge, the wear, the paint amounts), the send pacing, the receiver's variables.
add_executable(st_look_rules_tests tests/look_rules_tests.cpp)
target_include_directories(st_look_rules_tests PRIVATE native/mod)
target_compile_options(st_look_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_look_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_look_rules_tests COMMAND st_look_rules_tests)
# ---- The difficulty between the two games, the pure part (native/mod/settings_rules.hpp; round 48 M14 G126): SETS (SCN1 type 14),
# the reading's message (the profile's GameDifficulty, the game's forced value), the send pacing, the compare, the one info-log line
# per mismatch, the opt-in follow of a sandboxed guest, the test op's targets.
add_executable(st_settings_rules_tests tests/settings_rules_tests.cpp)
target_include_directories(st_settings_rules_tests PRIVATE native/mod)
target_compile_options(st_settings_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_settings_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_settings_rules_tests COMMAND st_settings_rules_tests)
# Round 48 (M14 G24 + G25): the save channel's seal (AES-256-GCM via CNG, the GCM spec's vectors), pinning the first
# guest, the raw log's redaction and the Steam invite rules.
add_executable(st_link_security_tests tests/link_security_tests.cpp)
target_include_directories(st_link_security_tests PRIVATE native/mod)
target_link_libraries(st_link_security_tests PRIVATE st_net)
target_compile_options(st_link_security_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_link_security_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_link_security_tests COMMAND st_link_security_tests)

# Round 49 (M15 G131, M2 G06 / G07 / G10 / G11): the Steam transport's fixture tests (ported from Diamond Dogs Together) and
# this round's send config, quick status, pacing, restart and DST1 version tests. No Steam call; steamclient64 is never loaded.
add_executable(st_steam_transport_tests tests/steam_transport_tests.cpp)
target_include_directories(st_steam_transport_tests PRIVATE native/mod)
target_link_libraries(st_steam_transport_tests PRIVATE st_net)
target_compile_options(st_steam_transport_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_steam_transport_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_steam_transport_tests COMMAND st_steam_transport_tests)

# ---- Catcher fights after a capture, the pure part (native/mod/bt_catlink_rules.hpp; round 46 M12 G105): PairCatchers (class and
# place, one to one), her life follow, her hit measured, the host's gate / cap / floor, the seq ring, the retreat and the test target.
add_executable(st_bt_catlink_rules_tests tests/bt_catlink_rules_tests.cpp)
target_include_directories(st_bt_catlink_rules_tests PRIVATE native/mod)
target_compile_options(st_bt_catlink_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_bt_catlink_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_bt_catlink_rules_tests COMMAND st_bt_catlink_rules_tests)

add_executable(st_throw_rules_tests tests/throw_rules_tests.cpp)
target_include_directories(st_throw_rules_tests PRIVATE native/mod)
target_compile_options(st_throw_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_throw_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_throw_rules_tests COMMAND st_throw_rules_tests)
add_executable(st_war_rules_tests tests/war_rules_tests.cpp)
target_include_directories(st_war_rules_tests PRIVATE native/mod)
target_compile_options(st_war_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_war_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_war_rules_tests COMMAND st_war_rules_tests)
add_executable(st_content_rules_tests tests/content_rules_tests.cpp)
target_include_directories(st_content_rules_tests PRIVATE native/mod)
target_compile_options(st_content_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_content_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_content_rules_tests COMMAND st_content_rules_tests)

# ---- World cargo, the pure part (native/mod/world_cargo_rules.hpp; round 43 M9 G68): the BAG1 census / request / answer wire,
# the rotation, the census pick, the host's cargo table (session ids by NameCode + place, owners, the pick-up race).
add_executable(st_world_cargo_rules_tests tests/world_cargo_rules_tests.cpp)
target_include_directories(st_world_cargo_rules_tests PRIVATE native/mod)
target_compile_options(st_world_cargo_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_world_cargo_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_world_cargo_rules_tests COMMAND st_world_cargo_rules_tests)

# ---- lost_take, the pure part (native/mod/lost_take_rules.hpp; round 50, r14): her pick-up of a piece both worlds have holds
# (hides) his piece for her; the decision, the hold steps, the can-move list test, the PICKED wire.
add_executable(st_lost_take_rules_tests tests/lost_take_rules_tests.cpp)
target_include_directories(st_lost_take_rules_tests PRIVATE native/mod)
target_compile_options(st_lost_take_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_lost_take_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_lost_take_rules_tests COMMAND st_lost_take_rules_tests)

# ---- cargo_drop, the pure part (native/mod/cargo_drop_rules.hpp; r15 B2): her PICK / DROP / GONE, the host's ledger and decisions,
# the outbox, the settle rule, guest_pack_clean's and cargo_story_lock's choices
add_executable(st_cargo_drop_rules_tests tests/cargo_drop_rules_tests.cpp)
target_include_directories(st_cargo_drop_rules_tests PRIVATE native/mod)
target_compile_options(st_cargo_drop_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_cargo_drop_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_cargo_drop_rules_tests COMMAND st_cargo_drop_rules_tests)

# ---- The guest's saved state on the host's machine, the pure part (native/mod/guest_state_rules.hpp; round 50, r14): the
# file text, the save's play time, which part applies after a load, unlock filtering, the vitals, the position rule, GST1.
add_executable(st_guest_state_rules_tests tests/guest_state_rules_tests.cpp)
target_include_directories(st_guest_state_rules_tests PRIVATE native/mod)
target_compile_options(st_guest_state_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_guest_state_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_guest_state_rules_tests COMMAND st_guest_state_rules_tests)

# ---- The hand-over, the pure part (native/mod/handover_rules.hpp; round 43 M9 G69): what a proxy is made for (the rule
# table), the grant decision, the BAG1 HAND / PROXY wire, the host's holds (an exactly-once return), the guest's proxies.
add_executable(st_handover_rules_tests tests/handover_rules_tests.cpp)
target_include_directories(st_handover_rules_tests PRIVATE native/mod)
target_compile_options(st_handover_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_handover_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_handover_rules_tests COMMAND st_handover_rules_tests)

# ---- Structure leftovers, the pure part (native/mod/world_rules.hpp; round 44 M10 G77 + G79): the pods part, the build tools,
# the refused build's consumed tool (the refund), the pick-up's gained piece, the both-at-once arbitration, her own pods.
add_executable(st_world_leftover_tests tests/world_leftover_tests.cpp)
target_include_directories(st_world_leftover_tests PRIVATE native/mod)
target_compile_options(st_world_leftover_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_world_leftover_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_world_leftover_tests COMMAND st_world_leftover_tests)

# ---- Her delivery of the host's order cargo, the pure part (native/mod/delivery_rules.hpp; round 43 M9 G67 + G74): the gate, the
# BAG1 delivery request / answer wire, the host's check, his ledger (exactly once per delivery id), his order watch, her pending
# deliveries (resends, giving up on link time only), the info-log lines.
add_executable(st_delivery_rules_tests tests/delivery_rules_tests.cpp)
target_include_directories(st_delivery_rules_tests PRIVATE native/mod)
target_compile_options(st_delivery_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_delivery_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_delivery_rules_tests COMMAND st_delivery_rules_tests)

# ---- The guest's lockers, postboxes, MULE posts and recycling refused, the pure part (native/mod/store_guard_rules.hpp; round 43
# M9 G70 + G72 phase 1): the gate, what a slot is (box), a move's verdict (take / store / recycle), her info-log lines, the throttle.
add_executable(st_store_guard_rules_tests tests/store_guard_rules_tests.cpp)
target_include_directories(st_store_guard_rules_tests PRIVATE native/mod)
target_compile_options(st_store_guard_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_store_guard_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_store_guard_rules_tests COMMAND st_store_guard_rules_tests)

# ---- MULE cargo theft, the pure part (native/mod/mule_theft_rules.hpp; round 43 M9 G73): the gate, the hold and MULE post picks,
# the theft decision (her own pack never; the reach; the cooldown; an old guest), her camp flag and the mover's suppression, THEFT
# (BAG1 type 9), the info-log lines.
add_executable(st_mule_theft_rules_tests tests/mule_theft_rules_tests.cpp)
target_include_directories(st_mule_theft_rules_tests PRIVATE native/mod)
target_compile_options(st_mule_theft_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_mule_theft_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_mule_theft_rules_tests COMMAND st_mule_theft_rules_tests)

# ---- Buddy and delivery bots, the pure part (native/mod/bot_rules.hpp; round 44 M10 G75): the gate, out / owner, the hold bits,
# her dispatch, the wrong-Sam check, BOT1, the host's velocity, the match (GUID, sticky id, nearest), the extrapolation, the place
# error.
add_executable(st_bot_rules_tests tests/bot_rules_tests.cpp)
target_include_directories(st_bot_rules_tests PRIVATE native/mod)
target_compile_options(st_bot_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_bot_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_bot_rules_tests COMMAND st_bot_rules_tests)

# ---- Floating carriers, the pure part (native/mod/carrier_rules.hpp; round 44 M10 G76): the gate, the root walk, the hold, the
# identity match (actor id + home), the host-validated ownership, CAR1, the send rate, the extrapolation, the place error, the tow.
add_executable(st_carrier_rules_tests tests/carrier_rules_tests.cpp)
target_include_directories(st_carrier_rules_tests PRIVATE native/mod)
target_compile_options(st_carrier_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_carrier_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_carrier_rules_tests COMMAND st_carrier_rules_tests)

# ---- A shared vehicle's battery, the pure part (native/mod/vehicle_battery_rules.hpp; round 44 M10 G83): VBT1, the owner rule,
# the apply decision (epochs, tolerance, host pays), the handoff.
add_executable(st_vehicle_battery_rules_tests tests/vehicle_battery_rules_tests.cpp)
target_include_directories(st_vehicle_battery_rules_tests PRIVATE native/mod)
target_compile_options(st_vehicle_battery_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_vehicle_battery_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_vehicle_battery_rules_tests COMMAND st_vehicle_battery_rules_tests)

# ---- The garage and online vehicles, the pure part (native/mod/garage_rules.hpp; round 44 M10 G82 + G85): PARK (SVM1 type 55),
# the parking census and its comparison, the guest's store decision, the host's admission of online vehicles.
add_executable(st_garage_rules_tests tests/garage_rules_tests.cpp)
target_include_directories(st_garage_rules_tests PRIVATE native/mod)
target_compile_options(st_garage_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_garage_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_garage_rules_tests COMMAND st_garage_rules_tests)

# ---- Cargo in shared vehicles, the pure part (native/mod/vehicle_cargo_rules.hpp; round 43 M9 G71): the gate, VCAR (BAG1 type 8),
# the vehicle's frame, her copy's memo and clear decision, the props, her refused load / take and its line, her unload pick.
add_executable(st_vehicle_cargo_rules_tests tests/vehicle_cargo_rules_tests.cpp)
target_include_directories(st_vehicle_cargo_rules_tests PRIVATE native/mod)
target_compile_options(st_vehicle_cargo_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_vehicle_cargo_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_vehicle_cargo_rules_tests COMMAND st_vehicle_cargo_rules_tests)

# ---- The private room and the partner, the pure part (native/mod/room_rules.hpp; round 42 M8 G65): when a player counts as
# in the room (the hidden poses with kPoseRoom), the receiver's visit (one info-log line, the repost window, the way back).
add_executable(st_room_rules_tests tests/room_rules_tests.cpp native/mod/pose_wire.cpp)
target_include_directories(st_room_rules_tests PRIVATE native/mod)
target_compile_options(st_room_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_room_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_room_rules_tests COMMAND st_room_rules_tests)

# ---- Round 48 (M14 G121 / G122 / G129): the partner's presence, the pure part (native/mod/presence_rules.hpp): the tag's own
# gates, the activity watch and its notice, the lift hold after the private room, the NPC double guard (story codes, locations).
add_executable(st_presence_rules_tests tests/presence_rules_tests.cpp native/mod/pose_wire.cpp)
target_include_directories(st_presence_rules_tests PRIVATE native/mod)
target_compile_options(st_presence_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_presence_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_presence_rules_tests COMMAND st_presence_rules_tests)

# ---- Round 13 (the hologram report): the partner body chain's climb back and its held load clocks, the pure part
# (native/mod/body_chain_rules.hpp), and presence_rules.hpp's first-joint wait while the partner's game is stopped.
add_executable(st_body_chain_rules_tests tests/body_chain_rules_tests.cpp native/mod/pose_wire.cpp)
target_include_directories(st_body_chain_rules_tests PRIVATE native/mod)
target_compile_options(st_body_chain_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_body_chain_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_body_chain_rules_tests COMMAND st_body_chain_rules_tests)

# ---- Round 17 (R3, a tester's stutter while hosting): the cost line's window, the actor index's budget / age and the alone gates,
# the pure part (native/mod/perf_rules.hpp).
add_executable(st_perf_rules_tests tests/perf_rules_tests.cpp)
target_include_directories(st_perf_rules_tests PRIVATE native/mod)
target_compile_options(st_perf_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_perf_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_perf_rules_tests COMMAND st_perf_rules_tests)

# ---- Round 13 (the guest "flying in the air infinitely"): the self view's throw guard, the pure part
# (native/mod/self_throw_rules.hpp).
add_executable(st_self_throw_rules_tests tests/self_throw_rules_tests.cpp)
target_include_directories(st_self_throw_rules_tests PRIVATE native/mod)
target_compile_options(st_self_throw_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_self_throw_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_self_throw_rules_tests COMMAND st_self_throw_rules_tests)

# ---- Round 48 (M14 G124): the mod's lines by the game's language, the name prefix and the game fonts (native/mod/loc_rules.hpp)
add_executable(st_loc_rules_tests tests/loc_rules_tests.cpp)
target_include_directories(st_loc_rules_tests PRIVATE native/mod)
target_compile_options(st_loc_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_loc_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_loc_rules_tests COMMAND st_loc_rules_tests)

# ---- The F9 Player tab's Heal and time rows in a co-op session, the pure part (native/mod/player_tab_rules.hpp; round 42 M8
# G66): Heal off on the host's real save in a host_save session, time never on a real save and off on the guest under weather
# sync (bt_weather=2), Teleport to partner for both.
add_executable(st_player_tab_rules_tests tests/player_tab_rules_tests.cpp)
target_include_directories(st_player_tab_rules_tests PRIVATE native/mod)
target_compile_options(st_player_tab_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_player_tab_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_player_tab_rules_tests COMMAND st_player_tab_rules_tests)

# ---- Fragile's porter suit in Sam's suit colours, the pure part (native/mod/suit_colour_math.hpp): the colour -> constant
# textures mapping (her own look at 0, the palette scaled to her navy, the silver / gold metals), the debug override.
add_executable(st_suit_colour_tests tests/suit_colour_tests.cpp)
target_include_directories(st_suit_colour_tests PRIVATE native/mod)
target_compile_options(st_suit_colour_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_suit_colour_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_suit_colour_tests COMMAND st_suit_colour_tests)

# ---- Shared structures (world sync), the pure part (native/mod/world_wire.*, world_rules.hpp): the SWS1 messages' strict codecs,
# the Record, the join check's bucket hashes, the binding, the guest build check, the removal classes, the online gate's verdict.
add_executable(st_world_wire_tests tests/world_wire_tests.cpp native/mod/world_wire.cpp)
target_include_directories(st_world_wire_tests PRIVATE native/mod)
target_compile_options(st_world_wire_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_world_wire_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_world_wire_tests COMMAND st_world_wire_tests)
# ---- The Net census's pure part (native/mod/net_census_rules.hpp, milestone M1 gap G04).
add_executable(st_net_census_tests tests/net_census_tests.cpp)
target_include_directories(st_net_census_tests PRIVATE native/mod)
target_compile_options(st_net_census_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_net_census_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_net_census_tests COMMAND st_net_census_tests)
# ---- Roads and signs' pure part (native/mod/road_rules.hpp, milestone M10 gaps G80 + G81): the auto-paver's completion,
# the host's road tracker and the story key's mix, the sign census.
add_executable(st_road_rules_tests tests/road_rules_tests.cpp)
target_include_directories(st_road_rules_tests PRIVATE native/mod)
target_compile_options(st_road_rules_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_road_rules_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_road_rules_tests COMMAND st_road_rules_tests)

# ---- The actor census's pure part (native/mod/actor_census_rules.hpp, milestone M3 gap G28): bot, cart and cargo keys
# that do not depend on actor ids, the per-kind summary and CRC.
add_executable(st_actor_census_tests tests/actor_census_tests.cpp)
target_include_directories(st_actor_census_tests PRIVATE native/mod)
target_compile_options(st_actor_census_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_actor_census_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
add_test(NAME st_actor_census_tests COMMAND st_actor_census_tests)

# ---- Fragile's textures (docs/textures.md): st_textures = the pure pixel code, PNG (WIC), hashes, the slot table and
# the manifest (the launcher now; the mod's loader later); st_textures_extract = the read-only Decima archive reader,
# the game's Oodle loaded by full path and the extraction plan: only the launcher's --extract-textures child and the
# tests link it, never the mod.
add_library(st_textures STATIC native/textures/tex_codec.cpp native/textures/png_wic.cpp native/textures/tex_hash.cpp
            native/textures/tex_manifest.cpp native/textures/tex_blob.cpp native/textures/suit_defaults.cpp
            native/textures/logo_recipe.cpp)
target_include_directories(st_textures PUBLIC native/textures)
# the ready-made colours' palette (suit_colour_math.hpp, header-only)
target_include_directories(st_textures PRIVATE native/mod)
target_compile_options(st_textures PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_textures PRIVATE UNICODE _UNICODE)
target_link_libraries(st_textures PUBLIC bcrypt windowscodecs ole32)
add_library(st_textures_extract STATIC native/textures/decima_archive.cpp native/textures/decima_core.cpp
            native/textures/oodle_dyn.cpp native/textures/extract_plan.cpp)
# native/mod/suit_colour_math.hpp (header only): Sam's palette colours for the swatches and previews
target_include_directories(st_textures_extract PRIVATE native/mod)
target_compile_options(st_textures_extract PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_textures_extract PRIVATE UNICODE _UNICODE)
target_link_libraries(st_textures_extract PUBLIC st_textures)
# Codecs, packing, mips, manifest, slot table, PNG, the archive reader on a synthetic archive and the extraction's
# folder rules on a temp folder (no game data).
add_executable(st_texture_tests tests/texture_tests.cpp)
target_include_directories(st_texture_tests PRIVATE native/mod)
target_compile_options(st_texture_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_texture_tests PRIVATE UNICODE _UNICODE)
target_link_libraries(st_texture_tests PRIVATE st_textures_extract)
add_test(NAME st_texture_tests COMMAND st_texture_tests)
# Round 8: Fragile's ready-made suit colours (suit_defaults.hpp): golden hashes from the Python model, the folder rule.
add_executable(st_suit_defaults_tests tests/suit_defaults_tests.cpp)
target_include_directories(st_suit_defaults_tests PRIVATE native/mod)
target_compile_options(st_suit_defaults_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_suit_defaults_tests PRIVATE UNICODE _UNICODE)
target_link_libraries(st_suit_defaults_tests PRIVATE st_textures_extract)
add_test(NAME st_suit_defaults_tests COMMAND st_suit_defaults_tests)
# Round 20: the Fragile Express logo (logo_recipe.hpp, logo_slots.hpp): the resampler, the wordmark's turn, the stamps.
add_executable(st_logo_tests tests/logo_tests.cpp)
target_include_directories(st_logo_tests PRIVATE native/mod)
target_compile_options(st_logo_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_logo_tests PRIVATE UNICODE _UNICODE)
target_link_libraries(st_logo_tests PRIVATE st_textures)
add_test(NAME st_logo_tests COMMAND st_logo_tests)
# Round 6 T2: the blob (build / strict validate), the STT1 messages, the receiver's reassembly and the sender's pacing.
add_executable(st_texture_wire_tests tests/texture_wire_tests.cpp native/mod/texture_wire.cpp)
target_include_directories(st_texture_wire_tests PRIVATE native/mod)
target_compile_options(st_texture_wire_tests PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_texture_wire_tests PRIVATE UNICODE _UNICODE)
target_link_libraries(st_texture_wire_tests PRIVATE st_textures)
add_test(NAME st_texture_wire_tests COMMAND st_texture_wire_tests)
# st_textool: hidden scenarios' bold generated test patterns over a textures folder's editable pictures (no game data).
add_executable(st_textool tools/textool/textool.cpp)
target_compile_options(st_textool PRIVATE ${ST_WARNINGS})
target_compile_definitions(st_textool PRIVATE UNICODE _UNICODE)
target_link_libraries(st_textool PRIVATE st_textures)

# ---- st_fakepeer: console stand-ins for the other players (UDP). Self-tests: the mod's own link as a host against one fake guest
# (the two-player path), three, and the seven an eight-player host takes.
add_executable(st_fakepeer tools/fakepeer/fakepeer.cpp tools/fakepeer/fake_guest.cpp tools/fakepeer/fake_guest.hpp tools/fakepeer/fake_rules.hpp
               native/mod/link.cpp native/mod/steam_owner.cpp native/mod/log.cpp native/mod/pose_wire.cpp native/mod/body_table.cpp
               native/mod/save_xfer.cpp native/mod/world_wire.cpp native/mod/enemy_wire.cpp native/mod/shot_wire.cpp)
target_include_directories(st_fakepeer PRIVATE native/mod)
target_compile_definitions(st_fakepeer PRIVATE "ST_BUILD_ID=\"${ST_BUILD_ID}\"" _CRT_SECURE_NO_WARNINGS)
target_compile_options(st_fakepeer PRIVATE ${ST_WARNINGS})
target_link_libraries(st_fakepeer PRIVATE st_net st_minhook bcrypt winmm ws2_32)
foreach(_fakes 1 3 7)
  add_test(NAME st_fakepeer_selftest_${_fakes} COMMAND st_fakepeer --selftest ${_fakes})
endforeach()
add_executable(st_fakepeer_tests tests/fakepeer_tests.cpp native/mod/pose_wire.cpp native/mod/body_table.cpp)
target_include_directories(st_fakepeer_tests PRIVATE native/mod tools/fakepeer)
target_compile_definitions(st_fakepeer_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
target_compile_options(st_fakepeer_tests PRIVATE ${ST_WARNINGS})
add_test(NAME st_fakepeer_tests COMMAND st_fakepeer_tests)

# ---- st_fun_link_tests: the mod's own link.cpp over loopback UDP, one process per player: the Fun modes' state frames
# (st_net_tests has no link.cpp). tests/fun_link_tests.cpp.
add_executable(st_fun_link_tests tests/fun_link_tests.cpp native/mod/link.cpp native/mod/steam_owner.cpp
               native/mod/log.cpp native/mod/pose_wire.cpp native/mod/fun_table.cpp)
target_include_directories(st_fun_link_tests PRIVATE native/mod)
target_compile_definitions(st_fun_link_tests PRIVATE "ST_BUILD_ID=\"${ST_BUILD_ID}\"" _CRT_SECURE_NO_WARNINGS)
target_compile_options(st_fun_link_tests PRIVATE ${ST_WARNINGS})
target_link_libraries(st_fun_link_tests PRIVATE st_net st_minhook)
add_test(NAME st_fun_link_tests_two COMMAND st_fun_link_tests 2)
add_test(NAME st_fun_link_tests_three COMMAND st_fun_link_tests 3)
set_tests_properties(st_fun_link_tests_two st_fun_link_tests_three PROPERTIES RESOURCE_LOCK st_fun_link_ports)

# ---- st_link_star_tests: the real link.cpp as a host over loopback UDP, one run per number of players (one host per process)
add_executable(st_link_star_tests tests/link_star_tests.cpp native/mod/link.cpp native/mod/steam_owner.cpp
               native/mod/log.cpp native/mod/pose_wire.cpp native/mod/fun_table.cpp)
target_include_directories(st_link_star_tests PRIVATE native/mod)
target_compile_definitions(st_link_star_tests PRIVATE "ST_BUILD_ID=\"${ST_BUILD_ID}\"" _CRT_SECURE_NO_WARNINGS)
target_compile_options(st_link_star_tests PRIVATE ${ST_WARNINGS})
target_link_libraries(st_link_star_tests PRIVATE st_net st_minhook bcrypt ws2_32)
foreach(_mode two three open eight)
  add_test(NAME st_link_star_tests_${_mode} COMMAND st_link_star_tests ${_mode})
endforeach()

# ---- devdash (tools/devdash): parser and API tests, only when a Python 3 is found (never needed to build)
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
  add_test(NAME st_devdash_tests
           COMMAND ${Python3_EXECUTABLE} -B -m unittest discover -s "${CMAKE_CURRENT_SOURCE_DIR}/tools/devdash" -p "test_*.py")
  # the round 27 enemy-target gate's verdict rules on a synthetic run-3 fixture (tests/fixtures/enemy-target-gate)
  add_test(NAME st_enemy_target_gate_tests
           COMMAND ${Python3_EXECUTABLE} -I -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/enemy_target_gate_test.py")
  add_test(NAME st_winhttp_proxy_tests
           COMMAND ${Python3_EXECUTABLE} -I -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/winhttp_proxy_patch_test.py")
endif()

# ---- Launcher (StrandedTogether.exe)
include(cmake/launcher.cmake OPTIONAL)

# ---- Hidden test environment (private-desktop game runs): tools/testenv
include(cmake/testenv.cmake OPTIONAL)
