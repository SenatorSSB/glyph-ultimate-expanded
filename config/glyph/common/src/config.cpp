#include "core/NativeTargetMetrics.hpp"
#include "button_positions.hpp"
#include "comms/backend_init.hpp"
#include "comms/ConfiguratorBackend.hpp"
#include "comms/GamecubeBackend.hpp"
#include "core/CommunicationBackend.hpp"
#include "core/config_usb_default_validation.hpp"
#include "core/KeyboardMode.hpp"
#include "core/Persistence.hpp"
#include "core/ProfileStore.hpp"
#include "core/mode_selection.hpp"
#include "core/ModeSelectionTransaction.hpp"
#include "core/ProfileSelection.hpp"
#include "core/ConfigWriteCandidate.hpp"
#include "core/PackageOwnership.hpp"
#include "core/BootDiagnostics.hpp"
#include "core/BootTiming.hpp"
#include "core/RecoveryInitialization.hpp"
#include "core/RuntimeIdentityService.hpp"
#include "core/state.hpp"
#include "display/DisplayMode.hpp"
#include "display/GlyphConfigMenu.hpp"
#include "display/InputDisplay.hpp"
#include "display/MenuButtonHints.hpp"
#include "display/RgbBrightnessMenu.hpp"
#include "display/RemapMenu.hpp"
#include "display/AboutMenu.hpp"
#include "display/OopsieMenu.hpp"
#include "display/Font4x7Fixed.h"
#include "icons/splashscreen.hpp"
#include "glyph_overrides.hpp"
#include "glyph_config_validation.hpp"
#include "config_rgb_target_domain.hpp"
#include "glyph_pinout.hpp"
#include "matrix_definition.hpp"
#include "reboot.hpp"
#include "stdlib.hpp"
#include "LEDTemplates.hpp"
#include "img/update.hpp"

#include <Adafruit_SSD1306.h>
#if defined(GLYPH_MK6_FINAL_USB_GAMEPAD_REENUMERATION) && GLYPH_MK6_FINAL_USB_GAMEPAD_REENUMERATION
#include <tusb.h>
#include "final_usb_gamepad.hpp"
#include "comms/RoutedUsbSession.hpp"
#endif
#include <config.pb.h>
#include "hardware/sync.h"
#include "pico/lock_core.h"
#include "pico/mutex.h"

extern bool LED_OK;
extern bool SCREEN_OK;

Config config = glyph_default_config();

DebouncedSwitchMatrixInput<num_rows, num_cols> matrix_input(
    row_pins,
    col_pins,
    matrix,
    DiodeDirection::COL2ROW
);

extern size_t current_mode_index;
CommunicationBackend **backends = nullptr;
size_t backend_count;
KeyboardMode *current_kb_mode = nullptr;
extern Ultimate ultimate_mode;
// Single core0 CDC reader in XInput; Configurator owns its separate session.
static runtime_identity::Service runtime_identity_service;

InputState inputs;

InputSource *input_sources[] = { &matrix_input };
size_t input_source_count = sizeof(input_sources) / sizeof(InputSource *);

#ifdef GLYPH_CHECKED_OLED
#include "core/GlyphOled.hpp"
static glyph_oled::Bus oled_bus;
Adafruit_SSD1306 display(128, 64, &oled_bus);
// Chords originate on core 0 independently of menu dispatch on core 1.
// Drain only a transfer that is already in progress, after storage has
// committed. No bus lock spans persistence or the normal gameplay loop.
auto_init_mutex(oled_frame_mutex);
#else
Adafruit_SSD1306 display(128, 64, &OLED_WIRE_INSTANCE);
#endif

bool failed_detection = false;
namespace {

// SDK runtime initializes .mutex_array before main launches core1. setup1 can
// therefore acquire this lock even while core0 has not entered setup yet.
auto_init_mutex(boot_state_mutex);

// Core0 writes the phase times before publishing normal boot. Core1 only
// consumes them after acquiring that publication. The two later milestones
// can race with the About page and are published under the same mutex.
boot_timing::Times boot_times;
uint32_t boot_start_ms=0, phase_start_ms=0;
void time_boot_stage(boot_diagnostics::Stage stage) {
    using Stage=boot_diagnostics::Stage;
    switch(stage) {
    case Stage::Enter: boot_start_ms=millis(); break;
    case Stage::StoreBegin: case Stage::BackendBegin: phase_start_ms=millis(); break;
    case Stage::StoreReady: boot_times.store_ms=millis()-phase_start_ms; break;
    case Stage::BackendDone: boot_times.backend_ms=millis()-phase_start_ms; break;
    default: break;
    }
}
__attribute__((noinline)) void mark_first_mode_ready() {
    // Single writer (core0); no lock, calls to millis or backend queries on
    // subsequent frames. Mode binding precedes entry to backend report service.
    static bool recorded=false;
    if(recorded || !backends[0]->CurrentGameMode())return;
    const uint32_t elapsed=millis()-boot_start_ms;
    mutex_enter_blocking(&boot_state_mutex);
    boot_times.first_mode_ready_ms=elapsed;
    mutex_exit(&boot_state_mutex);
    recorded=true;
}

enum class BootOutcome {
    Pending,
    Normal,
    StoredConfigRejected,
    StorageFailure,
    DefaultsRejected,
    StartupConfigRejected,
    RecoveryConfigurator
};
struct BootSnapshot {
    BootOutcome outcome = BootOutcome::Pending;
    bool display_ready = false;
};
BootSnapshot boot_state;
bool boot_display_ready=false;
ConfiguratorBackend *recovery_configurator = nullptr;

BootSnapshot read_boot_state() {
    mutex_enter_blocking(&boot_state_mutex);
    const BootSnapshot snapshot = boot_state;
    mutex_exit(&boot_state_mutex);
    return snapshot;
}

void publish_boot_state(BootOutcome outcome, bool display_ready) {
    mutex_enter_blocking(&boot_state_mutex);
    // A boot decision is permanent. No gameplay or menu path can clear refusal.
    if (boot_state.outcome == BootOutcome::Pending) {
        boot_state = BootSnapshot{ outcome, display_ready };
    }
    mutex_exit(&boot_state_mutex);
}

bool refused(BootOutcome outcome) {
    return outcome != BootOutcome::Pending && outcome != BootOutcome::Normal;
}

void draw_recovery_page(BootOutcome outcome) {
#ifdef GLYPH_CHECKED_OLED
    if (!oled_bus.Ok()) return;
#endif
    display.clearDisplay();
    display.setFont(nullptr);
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(0, 0);
    if (outcome == BootOutcome::RecoveryConfigurator) {
        display.println("Startup recovery");
    } else if (outcome == BootOutcome::StoredConfigRejected) {
        display.println("Stored Config rejected");
    } else if (outcome == BootOutcome::DefaultsRejected) {
        display.println("Config defaults rejected");
    } else if (outcome == BootOutcome::StartupConfigRejected) {
        display.println("Startup Config invalid");
    } else {
        display.println("Config storage failure");
    }
    display.println("Recovery required");
    display.println("Operation refused");
    display.print("Boot stage: ");
    display.println(boot_diagnostics::StageCode(watchdog_hw->scratch[3]));
    if(outcome==BootOutcome::RecoveryConfigurator)
        display.println(boot_diagnostics::RecoveryReady(watchdog_hw->scratch[3])
            ? "Check USB on host" : "Recovery starting");
    display.display();
}

// End this display/I2C frame before entering any storage or backend phase.
// Stage numbers describe the current phase, never successful installation.
__attribute__((noinline)) void show_boot_stage(boot_diagnostics::Stage stage) {
    time_boot_stage(stage);
    boot_diagnostics::Mark(watchdog_hw->scratch[3],stage);
#if defined(GLYPH_DEBUG_BOOT_DISPLAY) && GLYPH_DEBUG_BOOT_DISPLAY
    if(!boot_display_ready)return;
#ifdef GLYPH_CHECKED_OLED
    if (!oled_bus.Ok()) return;
#endif
    display.clearDisplay();
    display.setFont(nullptr);
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(0,0);
    display.println("Startup stage");
    display.println(boot_diagnostics::StageCode(watchdog_hw->scratch[3]));
    display.display();
#endif
}

void refuse_boot(BootOutcome outcome, bool display_ready) {
    watchdog_hw->scratch[0] = 0;
    watchdog_hw->scratch[1] = 0;
    if (display_ready) {
        draw_recovery_page(outcome);
    }
    // All core0 display work precedes release. Only core1 draws after acquire.
    publish_boot_state(outcome, display_ready);
}

// select_mode consumes a chord once and returns before core0 performs any file
// I/O. Both phases run in the same loop iteration with the same live backend.
uint8_t pending_chord_row1 = 0;
void request_mode_destination(CommunicationBackendId, size_t mode_index, const Config &live) {
    if (!pending_chord_row1 && mode_index < live.game_mode_configs_count &&
        mode_index < sizeof(live.game_mode_configs) / sizeof(live.game_mode_configs[0]))
        pending_chord_row1 = static_cast<uint8_t>(mode_index + 1);
}
__attribute__((noinline)) void commit_mode_destination(size_t backend_index, size_t mode_index) {
    watchdog_hw->scratch[0] = backend_index + 1;
    watchdog_hw->scratch[1] = mode_index + 1;
    watchdog_hw->scratch[2] = kCommittedModeDestination;
#ifdef GLYPH_CHECKED_OLED
    // Keep ownership through watchdog reset. A wedged core must not
    // prevent reset. The next boot independently checks the bus.
    (void)mutex_enter_timeout_ms(&oled_frame_mutex, 100);
#endif
    reboot_firmware();
}
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
__attribute__((noinline)) void persist_managed_chord(size_t mode_index) {
    const auto backend = backends[0]->BackendId();
    if (backend == COMMS_BACKEND_CONFIGURATOR || backend == COMMS_BACKEND_UNSPECIFIED) return;
    size_t selected = 0, route = 0;
    const auto id = config.game_mode_configs[mode_index].ultimate_profile_id;
    if (profile_selection::Persist(persistence, profile_store, ConfigWriteCandidate(), backend,
                                   id, mode_index, selected, route) == ModeDestinationResult::Saved)
        commit_mode_destination(route, selected);
}
#endif
__attribute__((noinline)) void persist_ordinary_chord(size_t mode_index) {
    size_t route = 0;
    if (persist_mode_destination(persistence, ConfigWriteCandidate(), backends[0]->BackendId(),
                                 mode_index, route) == ModeDestinationResult::Saved)
        commit_mode_destination(route, mode_index);
}

// Called only by core0, outside output generation. Never lend candidate state
// to the menu core. The pending ID remains occupied until this attempt returns.
__attribute__((noinline)) void service_profile_selection() {
    const uint32_t id = profile_selection::Pending();
    if (!id) return;
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    if (profile_selection::ServiceBrightness(id)) return;
#endif
    size_t mode_index = 0, backend_index = 0;
    const auto requested = profile_selection::RequestedBackend();
    const auto backend = requested == COMMS_BACKEND_UNSPECIFIED ? backends[0]->BackendId() : requested;
    const auto result = profile_selection::Persist(persistence, profile_store,
        ConfigWriteCandidate(), backend, id, current_mode_index,
        mode_index, backend_index);
    if (result == ModeDestinationResult::Saved) {
        watchdog_hw->scratch[0] = backend_index + 1;
        watchdog_hw->scratch[1] = mode_index + 1;
        watchdog_hw->scratch[2] = kCommittedModeDestination;
        reboot_firmware();
    }
    profile_selection::Complete();
}

// Recovery deliberately reuses the single source-owned Configurator transport
// and runs without gameplay or menu initialization. Core0 may update the boot
// display only while core1 is still waiting for the terminal publication.
void enter_recovery_configurator() {
    watchdog_hw->scratch[0] = 0;
    watchdog_hw->scratch[1] = 0;
    watchdog_hw->scratch[2] = 0;
    boot_diagnostics::Recovery(watchdog_hw->scratch[3],false);
    if(boot_display_ready)draw_recovery_page(BootOutcome::RecoveryConfigurator);
    const RecoveryInitialization recovery = initialize_recovery(
        persistence, profile_store, config, ConfigWriteCandidate(), validate_glyph_config);
    Serial.begin(115200);
    recovery_configurator = new ConfiguratorBackend(
        inputs, input_sources, input_source_count, config, Serial);
    recovery_configurator->SetRecoveryState(recovery.config_invalid, recovery.storage_available);
    boot_diagnostics::Recovery(watchdog_hw->scratch[3],true);
    if(boot_display_ready)draw_recovery_page(BootOutcome::RecoveryConfigurator);
    publish_boot_state(BootOutcome::RecoveryConfigurator, boot_display_ready);
}

}  // namespace

#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
uint32_t profile_selection::GamecubeSelectionPending() {
    const bool chord = managed_chord_held(inputs.buttons);
    if (inputs.mb1 || !backends[0]->CurrentGameMode()) {
        pending_chord_row1 = 0;
        return Pending();
    }
    return Pending() || pending_chord_row1 || chord;
}
#endif

__attribute__((noinline)) bool PrepareBootDisplay() {
    // Create GPIO input source and use it to read button states for checking button holds.
    matrix_input.UpdateInputs(inputs);

    // Sample the physical shortcuts before profile mappings become active.

#ifdef GLYPH_CHECKED_OLED
    if (oled_bus.Start()) {
        oled_bus.CheckAllocation(display.begin(SSD1306_SWITCHCAPVCC, 0x3C, false, false));
    }
    const bool display_ready = oled_bus.Ok();
#else
    Wire1.setSDA(OLED_SDA);
    Wire1.setSCL(OLED_SCL);
    Wire1.setClock(1'000'000UL);
    Wire1.begin();

    const bool display_ready = display.begin(SSD1306_SWITCHCAPVCC, 0x3C, false, false);
#endif
    if (display_ready) {
        display.clearDisplay();
    }

    // Check bootsel button hold as early as possible for safety.
    if (inputs.mb1) {
        // Show update splash image
        if (display_ready) {
            display.drawBitmap(0, 0, Bitmap_Update, 128, 64, 1);
            display.display();
        }

        FastLED.addLeds<NEOPIXEL, LED_PIN>(bootloaderRGB, LED_COUNT);
        FastLED.setMaxPowerInVoltsAndMilliamps(5, 200);
        FastLED.setMaxRefreshRate(0);
        FastLED.setBrightness(255);
        FastLED.show();

        reboot_bootloader();
    } else if (display_ready) {
        display.drawBitmap(0, 0, Bitmap_Glyph_Splashscreen, 128, 64, 1);
        display.display();
    }

#ifdef GLYPH_CHECKED_OLED
    return oled_bus.Ok();
#else
    return display_ready;
#endif
}

__attribute__((noinline)) bool MigrateBootLegacyConfiguration() {
        uint32_t legacy_ids[2] = {};
        uint8_t source_digest[32];
        if (!persistence.CaptureLegacySource(source_digest)) {
            enter_recovery_configurator();
            return false;
        }
        const ProfileStore::Status migration = profile_store.ImportLegacyStream(
            config, source_digest,
            [](void *, size_t index, UltimateProfile &profile) {
                return persistence.ReadLegacyProfile(index, profile) == Persistence::LoadResult::Loaded;
            }, nullptr, legacy_ids, 2);
        if (migration != ProfileStore::Status::Ok && migration != ProfileStore::Status::MigrationFenced) {
            enter_recovery_configurator();
            return false;
        }
        // Shared synchronous core0 scratch: no extra whole Config allocation or
        // automatic migration frame; bodies are streamed one at a time above.
        Config &compact = ConfigWriteCandidate();
        compact = config;
        if (!profile_store.PrepareCompact(compact) || !persistence.SaveConfig(compact) ||
            profile_store.CompleteMigration(compact) != ProfileStore::Status::Ok) {
            enter_recovery_configurator();
            return false;
        }
        config = compact;
        return true;
}

__attribute__((noinline)) bool InitializeBootBackends() {
    native_metrics::Calibrate();
    // Create array of input sources to be used.
    const size_t initialized_backend_count = initialize_backends(
        backends,
        inputs,
        input_sources,
        input_source_count,
        config,
        pinout,
        get_backend_config_default,
        get_usb_backend_config_default,
        &detect_console_at_boot,
        &init_secondary_backends_glyph
    );

    if (!is_valid_usb_default_index(config)) {
        enter_recovery_configurator();
        return false;
    }

    backend_count = initialized_backend_count;

    set_mode_destination_selector(request_mode_destination);
    setup_mode_activation_bindings(config.game_mode_configs, config.game_mode_configs_count, inputs.buttons);

    if(backend_count == 0) {
        failed_detection = true;
        backend_count = 1;
    }

#if defined(GLYPH_MK6_FINAL_USB_GAMEPAD_REENUMERATION) && GLYPH_MK6_FINAL_USB_GAMEPAD_REENUMERATION
    // The core attaches CDC before setup; gamepad constructors register their
    // final interfaces/identity later. Publish once after successful selection,
    // using the executing backend rather than the provisional detection backend.
    if (initialized_backend_count > 0 &&
        requires_final_usb_gamepad_reenumeration(backends[0]->BackendId())) {
        tud_disconnect();
        delay(10);
        if (backends[0]->BackendId() == COMMS_BACKEND_XINPUT) mark_final_xinput_attach();
        tud_connect();
    }
#endif

    return true;
}

void setup() {
    show_boot_stage(boot_diagnostics::Stage::Enter);
    const bool display_ready = PrepareBootDisplay();
    boot_display_ready=display_ready;
    show_boot_stage(boot_diagnostics::Stage::DisplayAttemptDone);

    // Defaults are private until validated and a complete stored load succeeds.
    // Boolean open failure cannot prove absence on the selected filesystem API.
    // Single core0 startup workspace, reset before the existing validation.
    static ConfigValidationError validation_error; validation_error = {};
    if (!persistence.SetValidator(validate_glyph_config) ||
        !persistence.ValidateConfig(config, validation_error)) {
        enter_recovery_configurator();
        return;
    }
    show_boot_stage(boot_diagnostics::Stage::ValidatorReady);
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    if (!persistence.PrepareBootStorage()) {
        enter_recovery_configurator();
        return;
    }
#endif
    show_boot_stage(boot_diagnostics::Stage::ConfigLoadBegin);
    const Persistence::LoadResult load_result = persistence.LoadConfigChecked(config);
    if (load_result != Persistence::LoadResult::Loaded) {
        enter_recovery_configurator();
        return;
    }
    show_boot_stage(boot_diagnostics::Stage::ConfigLoadDone);
    const uint32_t expected_incarnation = config.ultimate_profile_store_format == ProfileStore::kCompactConfigFormat
        ? config.ultimate_profile_store_incarnation : 0;
    show_boot_stage(boot_diagnostics::Stage::StoreBegin);
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
    const bool managed = config.ultimate_profile_store_format == ProfileStore::kCompactConfigFormat &&
                         config.ultimate_profile_root_format == 3;
    const bool opened = managed ? profile_store.BeginManagedBoot(config) :
                                  profile_store.Begin(expected_incarnation, config.ultimate_profile_root_format);
#else
    constexpr bool managed = false;
    const bool opened = profile_store.Begin(expected_incarnation, config.ultimate_profile_root_format);
#endif
    if (!opened || profile_store.IsReadOnlyRecovery()) {
        enter_recovery_configurator();
        return;
    }
    show_boot_stage(boot_diagnostics::Stage::StoreReady);
    show_boot_stage(boot_diagnostics::Stage::ReceiptBegin);
    if (config.ultimate_profile_store_format == ProfileStore::kCompactConfigFormat) {
        // A completed v1 store upgrade adds only the authenticated migration
        // provenance field; stable references and all user Config fields remain.
        if (!managed && !profile_store.ValidateCompactReceipt(config)) {
            Config &compact = ConfigWriteCandidate();
            compact = config;
            if (profile_store.MigrationPending() || !profile_store.PrepareCompact(compact) ||
                !persistence.SaveConfig(compact)) {
                enter_recovery_configurator();
                return;
            }
            config = compact;
        }
        if (profile_store.MigrationPending() &&
            profile_store.CompleteMigration(config) != ProfileStore::Status::Ok) {
            enter_recovery_configurator();
            return;
        }
    }
    show_boot_stage(boot_diagnostics::Stage::ReceiptDone);
    show_boot_stage(boot_diagnostics::Stage::MigrationBegin);
    if (config.ultimate_profile_store_format == 0 && config.ultimate_profiles_count != 0 &&
        !MigrateBootLegacyConfiguration()) return;

    // Persist the independent v2 acceptance marker before any ordinary store
    // mutation can be serviced, including a legacy Config with zero profiles.
    show_boot_stage(boot_diagnostics::Stage::MigrationDone);
    show_boot_stage(boot_diagnostics::Stage::LayoutBegin);
    if (!package_ownership::SupportedLayout(config)) {
        Config &compact = ConfigWriteCandidate();
        compact = config;
        if (!profile_store.PrepareCompact(compact) || !persistence.SaveConfig(compact)) {
            enter_recovery_configurator();
            return;
        }
        config = compact;
    }

    show_boot_stage(boot_diagnostics::Stage::LayoutDone);
    show_boot_stage(boot_diagnostics::Stage::BackendBegin);
    if (!InitializeBootBackends()) return;
    show_boot_stage(boot_diagnostics::Stage::BackendDone);

    show_boot_stage(boot_diagnostics::Stage::NormalPublishBegin);
    publish_boot_state(BootOutcome::Normal, display_ready);
}

void loop() {
    BootOutcome outcome = read_boot_state().outcome;
    if (outcome == BootOutcome::RecoveryConfigurator) {
        if (recovery_configurator != nullptr) recovery_configurator->SendReport();
        return;
    }
    // Only Pending can change between the recovery and normal-service gates.
    if (outcome == BootOutcome::Pending) outcome = read_boot_state().outcome;
    if (outcome != BootOutcome::Normal) return;
    if (backends == nullptr || backend_count == 0 || backends[0] == nullptr) return;
    // GameCube persistence requires the receiver's explicit idle admission,
    // including requests posted before a wait or while a prior report drains.
    if (backends[0]->BackendId() != COMMS_BACKEND_GAMECUBE ||
        static_cast<GamecubeBackend *>(backends[0])->SelectionIdleAdmitted()) {
        service_profile_selection();
    }
    select_mode(backends, backend_count, config);
    if (pending_chord_row1) {
        const size_t row = pending_chord_row1 - 1;
#if defined(GLYPH_PACKAGE_V1) && GLYPH_PACKAGE_V1
        if (!inputs.mb1 && backends[0]->CurrentGameMode() &&
            profile_selection::Prepared(row, backends[0]->BackendId())) {
            if (backends[0]->BackendId() != COMMS_BACKEND_GAMECUBE ||
                static_cast<GamecubeBackend *>(backends[0])->SelectionIdleAdmitted()) {
                pending_chord_row1 = 0;
                persist_managed_chord(row);
            }
        } else pending_chord_row1 = 0;
#else
        {
            pending_chord_row1 = 0;
            persist_ordinary_chord(row);
        }
#endif
    }
    mark_first_mode_ready();

    for (size_t i = 0; i < backend_count; i++) {
        backends[i]->SendReport();
    }

    // Complete viewer records precede identity writes; output generation is finished.
    runtime_identity_service.Poll(Serial, backends[0], config, profile_store, ultimate_mode, millis());
    native_metrics::ServiceCore(0);

    if (current_kb_mode != nullptr) {
        current_kb_mode->SendReport(backends[0]->GetInputs());
    }
}

/* Second core handles OLED display */
IntegratedDisplay *display_backend = nullptr;

boot_timing::Times boot_timing::Snapshot() {
    mutex_enter_blocking(&boot_state_mutex);
    const Times times=boot_times;
    mutex_exit(&boot_state_mutex);
    return times;
}

void transfer_dashboard() {
#ifdef GLYPH_CHECKED_OLED
    if (!mutex_try_enter(&oled_frame_mutex, nullptr)) {
        display_backend->Disable(); // Core 0 has already committed a reset.
        return;
    }
    display.display();
    mutex_exit(&oled_frame_mutex);
    if (!oled_bus.Ok()) {
        display_backend->Disable();
        return;
    }
#else
    display.display();
#endif
    // Only core1 calls this display callback. Capture the first completed
    // ordinary dashboard transfer, excluding splash/recovery/menu frames.
    static bool recorded=false;
    if(recorded || !boot_display_ready || !display_backend)return;
    const auto mode=display_backend->CurrentDisplayMode();
    if(mode!=DISPLAY_MODE_BUTTON_HINTS && mode!=DISPLAY_MODE_VIEWER)return;
    const uint32_t elapsed=millis()-boot_start_ms;
    mutex_enter_blocking(&boot_state_mutex);
    boot_times.first_dashboard_ms=elapsed;
    mutex_exit(&boot_state_mutex);
    recorded=true;
}

InputDisplay *input_viewer = nullptr;

/* Second core also handles RGB */
NeoPixelBackend<LED_PIN, LED_COUNT> *led_backend = nullptr;

void setup1() {
    BootSnapshot snapshot = read_boot_state();
    while (snapshot.outcome == BootOutcome::Pending) {
        delay(1);
        snapshot = read_boot_state();
    }
    if (refused(snapshot.outcome)) {
        return;
    }
    // These have to be initialized after validated backends.
    static RgbBrightnessMenu rgb_brightness_menu(config);
    static AboutMenu about_menu(config);
    static RemapMenu remap_menu;

    /** rgb zone **/
    led_backend = new NeoPixelBackend<LED_PIN, LED_COUNT>(
        inputs,
        input_sources,
        input_source_count,
        pixel_to_button_mappings,
        config.rgb_configs,
        config.rgb_configs_count,
        config.rgb_brightness
    );

    /** screen zone **/
    CommunicationBackendId primary_backend_id = backends[0]->BackendId();
    static MenuButtonHints menu_button_hints(backends, backend_count);
    static InputDisplay input_display(
        platform_fighter_buttons,
        platform_fighter_buttons_count,
        primary_backend_id
    );
    static GlyphConfigMenu config_menu(config, backends, backend_count);

    static OopsieMenu oopsie_menu(config, backends, backend_count);

    static DisplayMode *display_modes[] = {
        &menu_button_hints,
        &input_display,
        &config_menu,
        &rgb_brightness_menu,
        &about_menu,
        &oopsie_menu,
        &remap_menu
    };
    size_t display_modes_count = count_of(display_modes);

    input_viewer = &input_display;

    // clang-format off
    display_backend = new IntegratedDisplay(
        inputs,
        display,
        []() { display.clearDisplay(); },
        transfer_dashboard,
        DisplayControls{ .back = BTN_MB1, .down = BTN_MB3, .up = BTN_MB2, .enter = BTN_MB4 },
        display_modes,
        display_modes_count
    );
    // clang-format on
#ifdef GLYPH_CHECKED_OLED
    if (!snapshot.display_ready || !oled_bus.Ok()) display_backend->Disable();
#endif
    if(failed_detection) {
        display_backend->SetDisplayMode(DISPLAY_MODE_OOPSIE);
        return;
    }


    if(backends[0]->BackendId() == COMMS_BACKEND_CONFIGURATOR) {
        display_backend->SetDisplayMode(DISPLAY_MODE_REMAPPER);
    } else {
        display_backend->SetDisplayMode(
            config.default_dashboard_option == DASHBOARD_INPUT_VIEWER ? DISPLAY_MODE_VIEWER
                                                                    : DISPLAY_MODE_BUTTON_HINTS
        );
    }
    if(display_backend->CurrentDisplayMode() == DISPLAY_MODE_REMAPPER) {
        display_backend->SendReport();
        FastLED.setBrightness(0);
        FastLED.show();
    }
}

void dummyloop() {
    display_backend->SendReport();
}

void loop1() {
    native_metrics::ServiceCore(1);
    const BootSnapshot snapshot = read_boot_state();
    if (refused(snapshot.outcome)) {
        if (snapshot.display_ready) {
            draw_recovery_page(snapshot.outcome);
        }
        return;
    }
    if (snapshot.outcome != BootOutcome::Normal) return;
    if (display_backend == nullptr) {
        return;
    }

#ifdef GLYPH_CHECKED_OLED
    // Only core 1 posts menu selections, after a completed transfer.
    // The mailbox stays occupied until refusal or hardware reset.
    if (profile_selection::Pending()) {
        delay(1);
        return;
    }
    if (!oled_bus.Ok()) delay(1);
#endif
    if(failed_detection) {
        if(!watchdog_caused_reboot()) {
            FastLED.setBrightness(0);
            FastLED.show();
            dummyloop();
            return;
        }
    }

    if(display_backend->CurrentDisplayMode() == DISPLAY_MODE_REMAPPER) {
        return;
    }

    if (backends[0] != nullptr && backends[0]->CurrentGameMode() != nullptr &&
        display_backend->CurrentGameMode() != backends[0]->CurrentGameMode()) {
        display_backend->SetGameMode(backends[0]->CurrentGameMode());
        led_backend->SetGameMode(backends[0]->CurrentGameMode());
    }

    /* 
        This is a hack that only exists for NES mode at the moment 
        It's very, very sensitive about what we do on the other core
        I don't like it but it works.
    */
    bool is_nes = (backends[0] != nullptr && backends[0]->BackendId() == COMMS_BACKEND_NES);

    // Update input display layout.
    if (display_backend->CurrentGameMode() != nullptr) {
        if(!is_nes || SCREEN_OK) {
            GameModeConfig *mode_config = display_backend->CurrentGameMode()->GetConfig();
            switch (mode_config->layout_plate) {
                case LAYOUT_PLATE_UNSPECIFIED:
                case LAYOUT_PLATE_EVERYTHING:
                    input_viewer->UpdateButtonLayout(full_layout_buttons, full_layout_buttons_count);
                    break;
                case LAYOUT_PLATE_FGC:
                    input_viewer->UpdateButtonLayout(fgc_buttons, fgc_buttons_count);
                    break;
                case LAYOUT_PLATE_SPLIT_FGC:
                    input_viewer->UpdateButtonLayout(split_fgc_buttons, split_fgc_buttons_count);
                    break;
                case LAYOUT_PLATE_PLATFORM_FIGHTER:
                    input_viewer->UpdateButtonLayout(
                        platform_fighter_buttons,
                        platform_fighter_buttons_count
                    );
                    break;
            }
        }
    }
    // Even a missing or obsolete default needs a functioning Profile menu.
    if (!is_nes || SCREEN_OK) {
        display_backend->SendReport();
        if (is_nes) SCREEN_OK = false;
    }

    if(led_backend != nullptr) {
        if(!is_nes) {
            led_backend->SendReport();
        } else if(LED_OK) {
            led_backend->SendReport();
            LED_OK = false;
        }
    }

}
