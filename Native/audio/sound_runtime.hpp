#pragma once

#include "audio/audio_bus.hpp"
#include "audio/audio_mixer.hpp"
#include "audio/hud_audio_bridge.hpp"
#include "audio/script_audio.hpp"
#include "audio/sound_scene.hpp"
#include "audio/weather_audio.hpp"
#include "hud/hud_layout.hpp"

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace pp::audio {

// Engine sound console commands and status messages from PrimalPrey.exe
// (SHA-256 4FE6AEB8...B6278) strings_gameplay.txt:
inline constexpr std::string_view kCmdStopSound = "stopsound";           // 0x005F3C1C
inline constexpr std::string_view kCmdAmbiSounds = "ambisounds";         // 0x005F36BC
inline constexpr std::string_view kCvarAmbientAnimals = "ambientanimals";      // 0x005F04A4
inline constexpr std::string_view kCvarAmbientAnimalsAlias = "ambient_animals"; // 0x005F4EAC
inline constexpr std::string_view kCvarSnd3DEnabled = "snd_3denabled";       // 0x006023F8
inline constexpr std::string_view kCvarSnd3DResolution = "snd_3dresolution"; // 0x00602408
inline constexpr std::string_view kCvarSnd3DSoftware = "snd_3dsoftware";     // 0x0060241C
inline constexpr std::string_view kMsgSound3DOn = "Set 3D sound buffers on.";   // 0x005F94BC
inline constexpr std::string_view kMsgSound3DOff = "Set 3D sound buffers off."; // 0x005F9528
inline constexpr std::string_view kMsgSoundOn = "Set sound on.";                // 0x005F9594
inline constexpr std::string_view kMsgSoundOff = "Set sound off.";              // 0x005F95F4
inline constexpr std::string_view kMsgAmbientAnimalsOn = "Set ambient animals on.";   // 0x005F9A6C
inline constexpr std::string_view kMsgAmbientAnimalsOff = "Set ambient animals off."; // 0x005F9AD4
inline constexpr std::string_view kKeyMapSound = "MapSound";                          // 0x005F6224
inline constexpr std::string_view kKeyMapSoundLoop = "MapSoundLoop";                  // 0x005F64F0
inline constexpr std::string_view kMsgRegisterMapEmitterPrefix =
    "Registering map sound emitter ";                                                 // 0x005F6500 ("%s")
inline constexpr std::string_view kMsgErrorLoadingEmitterPrefix =
    "Error loading sound emitter ";                                                   // 0x005FBCD0, 0x005FBD38, 0x005FBD58 ("%s")
inline constexpr std::string_view kMsgAmbientSoundRegisteredPrefix =
    "Ambient sound registered (";                                                     // 0x005FBEBC ("%d)")
inline constexpr std::string_view kMsgSoundRegisteredPrefix =
    "Sound registered - #";                                                           // 0x005FBEDC ("%d (%s)")
inline constexpr std::string_view kMsgErrorLoadingSoundPrefix =
    "Error loading sound ";                                                           // 0x005FBEFC ("%d!")
inline constexpr std::string_view kMsgRegisterSoundFailedPrefix =
    "[SSound::RegisterSound(LPCSTR, LPCSTR)] Failed to load sound [ ";                // 0x005FBCF0 ("%s:%s ]")
inline constexpr std::string_view kMsgStopDisabled = "[SSound::Stop] : Sound is disabled."; // 0x005FBE28
inline constexpr std::string_view kMsgStopNoSounds = "[SSound::Stop] : No sounds playing."; // 0x005FBE50
inline constexpr std::string_view kMsgStoppingSoundPrefix = "Stopping sound ";              // 0x005FBE78 ("%d")
inline constexpr std::string_view kMsgStopNotFoundPrefix =
    "[SSound::Stop] : Couldn't find buffer ";                                               // 0x005FBE8C ("%d")
inline constexpr std::string_view kMsgPlayDisabled = "[SSound::Play] : Sound is disabled."; // 0x005FBF18
inline constexpr std::string_view kMsgSoundsPlayedPrefix = "Sounds played ";                // 0x005FBF40 ("%d")
inline constexpr std::string_view kMsgListener3DDisabled =
    "[SSound::_Create3DListener] : 3D Sound is disabled."; // 0x005FBF54
inline constexpr std::string_view kMsgCreate3DBufferSwFallback =
    "[SSound::Create3DBuffer] : Hardware buffer failed - Creating in software..."; // 0x005FBF8C
inline constexpr std::string_view kMsgCreate3DBufferFailed =
    "[SSound::Create3DBuffer] : FAILED! Can't load 3D Buffer";                     // 0x005FBFD8
inline constexpr std::string_view kMsgCreate3DBufferCanNotLoad =
    "[SSound::Create3DBuffer] : Can't load 3D Buffer";                             // 0x005FC024, 0x005FC088
inline constexpr std::string_view kMsgCreate3DBufferNon3D =
    "[SSound::Create3DBuffer] : non-3DSoundBuffer";                                // 0x005FC058
inline constexpr std::string_view kMsgSoundUndefinedError =
    "Undefined DirectSound Error";                                                 // 0x0060B814
inline constexpr std::string_view kMsgPlayingQueuedHeaderPrefix = "------Playing "; // 0x005FC0BC ("%d Qued sounds ---------")
inline constexpr std::string_view kMsgPlayingQueuedVolume = " Volume ";            // 0x005FC11C
inline constexpr std::string_view kMsgPlayingQueuedDistance3D = " (3D) Distance "; // 0x005FC128
inline constexpr std::string_view kMsgSoundNotLoadedKb = " k] (not loaded [";     // 0x005FC1DC
inline constexpr std::string_view kMsgAmbientAnimalPrefix = "STAAmbientAnimal";   // 0x005FC234 ("%d")
inline constexpr std::string_view kMsgSoundCmdHelp =
    "Allows you to perform certain actions with the sound object";                // 0x005F0770
inline constexpr std::string_view kMsgSoundCmdShowHelp =
    " SHOW - Shows info about current sound buffers";                             // 0x005F07AC
inline constexpr std::string_view kMsgSoundCmdShowEmitterHelp =
    " SHOWEMITTER - Shows info about sounds positioned on the map";               // 0x005F07DB
inline constexpr std::string_view kMsgDinoSoundInitPrefix =
    "[SDinoSound::Initialize]";                                                   // 0x005FB950
inline constexpr std::string_view kMsgDinoSoundInitOff =
    "[SDinoSound::Initialize] : Sound is turned off";                             // 0x005FB991
inline constexpr std::string_view kMsgDinoSoundInitSelectedDriver =
    "[SDinoSound::Initialize] : Attempting to load selected sound driver";        // 0x005FB9C4
inline constexpr std::string_view kMsgDinoSoundInitDefaultDriver =
    "[SDinoSound::Initialize] : Attempting to load default sound driver";         // 0x005FBA0C
inline constexpr std::string_view kMsgDinoSoundInit8BitFailed =
    "[SDinoSound::Initialize] : 8 bit Sound Initialization failed";               // 0x005FBA50
inline constexpr std::string_view kMsgDinoSoundInit16BitFailed =
    "[SDinoSound::Initialize] : 16 bit Sound Initialization failed";              // 0x005FBA90
inline constexpr std::string_view kMsgDinoSoundInitSunstorm3D =
    "[SDinoSound::Initialize] : DirectSound 3D NOT Selected - using Sunstorm 3D Sound"; // 0x005FBAFC
inline constexpr std::string_view kMsgDinoSoundInitMaxHwBuffers =
    "[SDinoSound::Initialize] : Max Hardware Buffers All Types: ";                // 0x005FBB50
inline constexpr std::string_view kMsgDinoSoundInitFreeHwBuffers =
    "[SDinoSound::Initialize] : Free Hardware Buffers All Types: ";               // 0x005FBB90
inline constexpr std::string_view kMsgDinoSoundInitMax3DHwBuffers =
    "[SDinoSound::Initialize] : Max 3D Hardware Buffers All: ";                   // 0x005FBBD0
inline constexpr std::string_view kMsgDinoSoundInitFree3DHwBuffers =
    "[SDinoSound::Initialize] : Free 3D Hardware Buffers All: ";                  // 0x005FBC0C
inline constexpr std::string_view kMsgDinoSoundInitMax3DHwStaticBuffers =
    "[SDinoSound::Initialize] : Max 3D Hardware Buffers Static: ";                // 0x005FBC4C
inline constexpr std::string_view kMsgDinoSoundInitFree3DHwStaticBuffers =
    "[SDinoSound::Initialize] : Free 3D Hardware Buffers Static: ";               // 0x005FBC8C
inline constexpr std::string_view kMsgSoundBufferCleanupReleasePrefix =
    "[SDXSoundBuffer::Cleanup] : Releasing Sound Buffer - ";                      // 0x0060AE88 ("%s.")
inline constexpr std::string_view kMsgSoundBufferCleanupTotalsPrefix =
    "[SDXSoundBuffer::Cleanup] : Buffers = ";                                     // 0x0060AED8 ("%d, Memory = %d.")
inline constexpr std::string_view kMsgSoundCleanup =
    "[SDXSound::Cleanup] : Cleaning up DirectSound.";                             // 0x0060B04C
inline constexpr std::string_view kMsgSoundCreateInitialized =
    "[SDXSound::Create] : Sound Object Initialized.";                             // 0x0060B138
inline constexpr std::string_view kMsgListener3DCreated =
    "[SDXSound3DListener::Create] : 3D-Listener Created";                         // 0x0060BB04
inline constexpr std::string_view kMsgSoundBufferDurationInvalid =
    "[SDXSoundBuffer::GetDuration] : Invalid Sound Buffer Object.";               // 0x0060AF10
inline constexpr std::string_view kMsgSoundBufferDurationNoFormat =
    "[SDXSoundBuffer::GetDuration] : Could not get format.";                      // 0x0060AF50
inline constexpr std::string_view kMsgSoundDriversEnumeratedPrefix =
    "Sound drivers enumerated, ";                                                 // 0x0060B2F0 ("%d found")
inline constexpr std::string_view kMsgSoundDriverNoDrivers =
    "[SDXSound::GetDriverIndexFromModule] : No drivers";                          // 0x0060B314
inline constexpr std::string_view kMsgSoundDriverModuleNotFoundPrefix =
    "[SDXSound::GetDriverIndexFromModule] : Module ";                             // 0x0060B348 ("%s not found")
inline constexpr std::string_view kMsgSoundDoesDriverSupport3DHW =
    "[SDXSound::DoesDriverSupport3DHW]";                                          // 0x0060B384
inline constexpr std::string_view kMsgSoundDriverFound =
    "SOUND DRIVER FOUND:";                                                        // 0x0060B3E4
inline constexpr std::string_view kMsgCapMaxHw3DAll =
    "Max HW 3D All Buffers";                                                      // 0x0060B568
inline constexpr std::string_view kMsgCapMaxHw3DStatic =
    "Max HW 3D Static Buffers";                                                   // 0x0060B584
inline constexpr std::string_view kMsgCapMaxHw3DStreaming =
    "Max HW 3D Streaming Buffers";                                                // 0x0060B5A4
inline constexpr std::string_view kMsgCapFreeHw3DAll =
    "Free HW 3D All Buffers";                                                     // 0x0060B5C4
inline constexpr std::string_view kMsgCapFreeHw3DStatic =
    "Free HW 3D Static Buffers";                                                  // 0x0060B5E0
inline constexpr std::string_view kMsgCapFreeHw3DStreaming =
    "Free HW 3D Streaming Buffers";                                               // 0x0060B600
inline constexpr std::string_view kMsgCapTotalSoundCardMem =
    "Total Sound Card Memory";                                                    // 0x0060B624
inline constexpr std::string_view kMsgCapFreeSoundCardMem =
    "Free Sound Card Memory";                                                     // 0x0060B640
inline constexpr std::string_view kMsgCapMaxFreeBlockSoundCardMem =
    "Max Free Block of Sound Card Memory";                                        // 0x0060B65C
inline constexpr std::string_view kMsgSoundBufferLoadNoObject =
    "[SDXSoundBuffer::Load] : Failed to create sound object before creating buffer!"; // 0x0060AE38
inline constexpr std::string_view kMsgSoundCreateFailed =
    "[SDXSound::Create] : Unable to create DirectSound object";                   // 0x0060B07C
inline constexpr std::string_view kMsgSoundCreateCoopFailed =
    "[SDXSound::Create] : Unable to Set DirectSound cooperative level";           // 0x0060B0B8
inline constexpr std::string_view kMsgSoundCreatePrimaryFailed =
    "[SDXSound::Create] : Unable to Create Primary SoundBuffer";                  // 0x0060B0FC
inline constexpr std::string_view kMsgSoundCreateExFailed =
    "[SDXSound::CreateEx] : Create failed";                                       // 0x0060B168
inline constexpr std::string_view kMsgSoundCreateExSetFormatFailed =
    "[SDXSound::CreateEx] : SetFormat failed";                                    // 0x0060B190
inline constexpr std::string_view kMsgSoundSetFormat =
    "[SDXSound::SetFormat]";                                                      // 0x0060B1BC
inline constexpr std::string_view kMsgSoundPrimaryFormatMismatch =
    "Actual Primary Sound Buffer Format doesn't match Requested.";                // 0x0060B244
inline constexpr std::string_view kMsgListener3DInvalidParams =
    "[SDXSound3DListener::Create] : Invalid Parameters!";                         // 0x0060BA5C
inline constexpr std::string_view kMsgListener3DInterfaceMissing =
    "[SDXSound3DListener::Create] : Interface IID_IDirectSound3DListener not found!"; // 0x0060BAB4
inline constexpr std::string_view kMsgListener3DFailed =
    "[SDXSound3DListener::Create] : Failed to create 3D-Listener!";               // 0x0060BB38
inline constexpr std::string_view kMsgSoundEmitterInvalidParams =
    "[SSoundEmitter::GetSoundFilePath] : Invalid Params";                         // 0x0060BCA0
inline constexpr std::string_view kMsgWaveOpenFailedPrefix =
    "[SWave::Load] : Unable to open file.(";                                      // 0x0060BDD8 ("%s)")
inline constexpr std::string_view kMsgWaveLoadFindResourceFailed =
    "[SWave::Load] : Unable to find resource.";                                   // 0x0060BE0C
inline constexpr std::string_view kMsgWaveLoadResourceFailed =
    "[SWave::Load] : Unable to load resource.";                                   // 0x0060BE38
inline constexpr std::string_view kMsgWaveLoadOpenResourceFailed =
    "[SWave::Load] : Unable to open resource.";                                   // 0x0060BE64
inline constexpr std::string_view kMsgWaveGetFormatInvalid =
    "[SWave::GetWaveFormat] : Wave file handle is Invalid.";                      // 0x0060BE90
inline constexpr std::string_view kMsgWaveGetFormatNoWave =
    "[SWave::GetWaveFormat] : Unable to find WAVE chunck.";                       // 0x0060BED8
inline constexpr std::string_view kMsgWaveGetFormatNoFmt =
    "[SWave::GetWaveFormat] : Unable to find fmt chunck.";                        // 0x0060BF10
inline constexpr std::string_view kMsgWaveGetFormatReadError =
    "[SWave::GetWaveFormat] : Error reading Format Info.";                        // 0x0060BF48
inline constexpr std::string_view kMsgWaveGetFormatLengthInvalid =
    "[SWave::GetWaveFormatLength] : Wave file handle is Invalid.";                // 0x0060BF80
inline constexpr std::string_view kMsgWaveGetFormatLengthNoWave =
    "[SWave::GetWaveFormatLength] : Unable to find WAVE chunck.";                 // 0x0060BFD0
inline constexpr std::string_view kMsgWaveGetFormatLengthNoFmt =
    "[SWave::GetWaveFormatLength] : Unable to find fmt chunck.";                  // 0x0060C00C
inline constexpr std::string_view kMsgWaveGetFormatLengthReadError =
    "[SWave::GetWaveFormatLength] : Error reading Format Info.";                  // 0x0060C048
inline constexpr std::string_view kMsgWaveGetDataLengthInvalid =
    "[SWave::GetWaveDataLength] : Wave file handle is Invalid.";                  // 0x0060C084
inline constexpr std::string_view kMsgWaveGetDataLengthNoWave =
    "[SWave::GetWaveDataLength] : Unable to find WAVE chunck.";                   // 0x0060C0D0
inline constexpr std::string_view kMsgWaveGetDataLengthNoFmt =
    "[SWave::GetWaveDataLength] : Unable to find fmt chunck.";                    // 0x0060C10C
inline constexpr std::string_view kMsgWaveGetDataInvalid =
    "[SWave::GetWaveData] : Wave file handle is Invalid.";                        // 0x0060C148
inline constexpr std::string_view kMsgWaveGetDataNoWave =
    "[SWave::GetWaveData] : Unable to find WAVE chunck.";                         // 0x0060C190
inline constexpr std::string_view kMsgWaveGetDataNoFmt =
    "[SWave::GetWaveData] : Unable to find fmt chunck.";                          // 0x0060C1C4
inline constexpr std::string_view kMsgWaveGetDataInconsistent =
    "[SWave::GetWaveData] : Inconsistent data lengths returned.";                 // 0x0060C1F8
inline constexpr std::string_view kMsgWaveGetDataAllocFailed =
    "[SWave::GetWaveData] : Unable to allocate memory.";                          // 0x0060C234
inline constexpr std::string_view kMsgWaveGetDataReadError =
    "[SWave::GetWaveData] : Error reading Wave Data.";                            // 0x0060C268
inline constexpr std::string_view kMsgWaveConvertAcmMetrics =
    "[SWave::ConvertToPCM] Could not get acm metrics";                            // 0x0060C29C
inline constexpr std::string_view kMsgWaveConvertSuggestedFormat =
    "[SWave::ConvertToPCM] Could not get a suggested format";                     // 0x0060C2D0
inline constexpr std::string_view kMsgWaveConvertOpenStream =
    "[SWave::ConvertToPCM] Could not open a MM stream";                           // 0x0060C308
inline constexpr std::string_view kMsgWaveConvertDriverDetails =
    "[SWave::ConvertToPCM] Could not get the driver details";                     // 0x0060C33C
inline constexpr std::string_view kMsgWaveConvertStreamSize =
    "[SWave::ConvertToPCM] Could not get the stream size";                        // 0x0060C374
inline constexpr std::string_view kMsgWaveConvertPrepareHeader =
    "[SWave::ConvertToPCM] Could not prepare the stream header";                  // 0x0060C3AC
inline constexpr std::string_view kMsgWaveConvertFailed =
    "[SWave::ConvertToPCM] Could not convert the stream";                         // 0x0060C3E8
inline constexpr std::string_view kMsgWaveConvertUnprepareHeader =
    "[SWave::ConvertToPCM] Could not unprepare the header";                       // 0x0060C41C
inline constexpr std::string_view kMsgGetActualPathNoWavPrefix =
    "[SDinoSound::_GetActualPath] Sound file load ("; // 0x005FBD8C ("%s) failed [no wav found]")
inline constexpr std::string_view kMsgGetActualPathExceptionPrefix =
    "[SDinoSound::_GetActualPath] Sound file load ("; // 0x005FBDD8 ("%s) failed [exception caught]")

struct SoundRuntimeStats {
    std::size_t updateCalls = 0;
    std::size_t dispatchedHudEvents = 0;
    std::size_t dispatchedCallBoxEvents = 0;
    std::size_t firedScheduledEvents = 0;
    std::size_t playedDinoCues = 0;
    std::size_t playedProjectileImpacts = 0;
    std::size_t playedThunder = 0;
    std::size_t playedManualCues = 0;
    std::size_t emitterPlays = 0;
    std::size_t culledSounds = 0;
    std::size_t activeVoices = 0;
    std::size_t activeEmitters = 0;
    std::size_t pendingScheduled = 0;

    std::size_t totalPlayedSounds() const noexcept {
        return dispatchedHudEvents + dispatchedCallBoxEvents + firedScheduledEvents +
               playedDinoCues + playedProjectileImpacts + playedThunder +
               playedManualCues + emitterPlays;
    }
};

struct EmitterAuditReport {
    std::size_t totalEmitters = 0;
    std::size_t resolvedEmitters = 0;
    std::vector<std::string> unresolvedIds;
    std::vector<std::string> diagnostics;
};

// Positioned map sound emitter corresponding to SSoundEmitter (0x005C7C68) and
// "ambisounds" (VA 0x005F36BC). Exact default range/attenuation coefficients
// remain pending full disassembly parity.
struct AmbientEmitter {
    std::string id;
    std::string cueOrStem;      // cue ID in AudioCueTable, or WAV stem in AudioBank
    SpatialSoundParams params{}; // position, min/maxDistance, rolloff, baseGain, loop
    double intervalSec = 0.0;   // > 0 for periodic one-shots; ignored when params.loop is true
    bool active = true;
    bool isAmbientAnimal = false; // gated by "ambientanimals" (VA 0x005F04A4)

    // Runtime state managed by SoundRuntime::update().
    VoiceHandle activeVoice = kInvalidVoice;
    double cooldownSec = 0.0;
    std::size_t playCount = 0;
    SpatialGainResult lastGains{};
};

// Unified headless audio runtime coordinator tying together:
//   - AudioBank (decoded corpus WAVs)
//   - AudioCueTable (default + Equip/Dinosaurs/Projectiles bindings)
//   - HudAudioDispatcher (HUD snapshot edge detection & listener sync)
//   - WeatherAudioController (ambient loop + deterministic thunder)
//   - ScheduledSoundQueue (delayed one-shots such as DeathDropSoundDelay)
//   - AreaLimitations sound scaling (PrimalPrey.exe VA 0x005F331C)
class SoundRuntime {
public:
    explicit SoundRuntime(IAudioBackend& backend) noexcept : backend_(backend) {}

    // Load WAV corpus from `audioDir` and optionally parse weather.sss,
    // Equip.sss, Dinosaurs.sss, and Projectiles.sss from `scriptsDir`.
    // Returns false if `audioDir` fails to load or any required script fails
    // to parse. Missing optional scripts are recorded in `errors` only if
    // unreadable.
    bool loadCorpus(const std::filesystem::path& audioDir,
                    const std::filesystem::path& scriptsDir,
                    std::vector<std::string>* errors = nullptr);

    // Populate cue defaults from the currently loaded bank (useful for
    // synthetic tests that inject clips directly via bank()).
    void populateDefaultCues();

    // Advance one frame: sync listener from HUD snapshot, cache AreaLimitations,
    // dispatch HUD edge/action audio events, tick scheduled one-shots, and
    // update positioned ambient map emitters (range culling & periodic shots).
    // If `liveTarget` is non-null, looping emitters, weather, and CallBox loops
    // receive live gain/pan updates through it; otherwise `backend_` is used.
    std::vector<CuePlayResult> update(const pp::hud::HudSnapshot& snapshot,
                                      double dtSec,
                                      const HudAudioTriggers& triggers = {},
                                      float eyeHeight = 0.0f,
                                      IAudioBackend* liveTarget = nullptr);

    // Positioned ambient map emitter management (SSoundEmitter / "ambisounds").
    // Returns false if `id` is empty. Replaces an existing emitter with the same `id`.
    bool addEmitter(AmbientEmitter emitter);
    bool removeEmitter(std::string_view id);
    bool setEmitterActive(std::string_view id, bool active);
    void stopAllEmitters() noexcept;
    void clearEmitters() noexcept;
    const AmbientEmitter* findEmitter(std::string_view id) const;
    const std::vector<AmbientEmitter>& emitters() const noexcept { return emitters_; }

    // Register a positioned map sound emitter matching PrimalPrey.exe
    // MapSound (0x005F6224) / MapSoundLoop (0x005F64F0) and format
    // "Registering map sound emitter <id>" (0x005F6500) into `outMessage`.
    bool registerMapSoundEmitter(std::string_view id,
                                 std::string_view cueOrStem,
                                 const Vec3& position,
                                 bool loop,
                                 float minDistance = 2.0f,
                                 float maxDistance = 120.0f,
                                 double intervalSec = 0.0,
                                 float baseGain = 1.0f,
                                 bool isAmbientAnimal = false,
                                 std::string* outMessage = nullptr);

    // Parse MapSound / MapSoundLoop lines from map/zone config text and register
    // each valid entry. Supported line forms (whitespace-separated, `#`/`;`/`//` comments):
    //   MapSound     <id> <cueOrStem> <x> <y> <z> [intervalSec] [maxDist] [gain] [animal]
    //   MapSoundLoop <id> <cueOrStem> <x> <y> <z> [maxDist] [minDist] [gain] [animal]
    // Returns the number of emitters successfully registered.
    std::size_t loadMapSoundEmitters(std::string_view configText,
                                     std::vector<std::string>* outLogs = nullptr,
                                     std::vector<std::string>* outErrors = nullptr);

    // Load MapSound / MapSoundLoop emitter definitions from a file path.
    // Returns false if the file cannot be read; otherwise returns true and
    // populates `outRegistered` with the number of registered emitters.
    bool loadMapSoundEmittersFromFile(const std::filesystem::path& path,
                                      std::size_t* outRegistered = nullptr,
                                      std::vector<std::string>* outLogs = nullptr,
                                      std::vector<std::string>* outErrors = nullptr);

    // Check whether `cueOrStem` resolves to a cue in AudioCueTable or a clip
    // in AudioBank.
    bool hasCueOrClip(std::string_view cueOrStem) const;

    // Validate all registered map sound emitters against AudioCueTable and
    // AudioBank, emitting PrimalPrey.exe-style registration/error diagnostics
    // (VAs 0x005FBCD0, 0x005FBEBC, 0x005FBEDC).
    EmitterAuditReport auditEmitters() const;

    // Diagnostic text formatters matching PrimalPrey.exe sound console commands:
    // - " SHOW - Shows info about current sound buffers" (VA 0x005F07AC)
    // - " SHOWEMITTER - Shows info about sounds positioned on the map" (VA 0x005F07DB)
    std::string formatSoundStatus() const;
    std::string formatSoundEmitters() const;

    // Runtime sound toggles matching PrimalPrey.exe console messages:
    // - "Set sound on." / "Set sound off." (VAs 0x005F9594, 0x005F95F4)
    // - "Set 3D sound buffers on." / "Set 3D sound buffers off." (VAs 0x005F94BC, 0x005F9528)
    // - "ambisounds" (VA 0x005F36BC)
    void setSoundEnabled(bool enabled) noexcept;
    bool soundEnabled() const noexcept { return soundEnabled_; }

    void setSound3DEnabled(bool enabled) noexcept { sound3DEnabled_ = enabled; }
    bool sound3DEnabled() const noexcept { return sound3DEnabled_; }

    // 3D audio quality cvars from PrimalPrey.exe strings_gameplay.txt:
    // - snd_3dresolution (0x00602408); exact DirectSound mode table is
    //   // PLACEHOLDER: pending PrimalPrey.exe parity.
    // - snd_3dsoftware   (0x0060241C); defaults true for headless software mixer.
    void setSound3DResolution(int resolution) noexcept;
    int sound3DResolution() const noexcept { return sound3DResolution_; }

    void setSound3DSoftware(bool software) noexcept { sound3DSoftware_ = software; }
    bool sound3DSoftware() const noexcept { return sound3DSoftware_; }

    // 3D attenuation model selector (default InverseClamped; DinoLinearMillibel
    // matches SDinoSound 0x004C009A..0x004C0144) and optional SSound 3D cull
    // threshold at distance >= 400.0f (0x004C5A0C).
    void setAttenuationModel(AttenuationModel model) noexcept { attenuationModel_ = model; }
    AttenuationModel attenuationModel() const noexcept { return attenuationModel_; }

    void setCull3DAt400(bool enabled) noexcept { cull3DAt400_ = enabled; }
    bool cull3DAt400() const noexcept { return cull3DAt400_; }

    void setAmbientSoundsEnabled(bool enabled) noexcept;
    bool ambientSoundsEnabled() const noexcept { return ambientSoundsEnabled_; }

    // Ambient animal wildlife toggle ("ambientanimals" 0x005F04A4 / "ambient_animals" 0x005F4EAC).
    // Stops and suppresses emitters marked `isAmbientAnimal` without muting SFX or general ambience.
    void setAmbientAnimalsEnabled(bool enabled) noexcept;
    bool ambientAnimalsEnabled() const noexcept { return ambientAnimalsEnabled_; }

    // Stops all active voices, emitters, weather/callbox loops, and scheduled
    // one-shots ("stopsound", VA 0x005F3C1C). Returns the number of voices
    // stopped (0 if sound is disabled or nothing was playing).
    std::size_t stopAllSounds(std::string* outMessage = nullptr) noexcept;

    // Stop a single active sound buffer/voice by handle, emitting authentic
    // SSound::Stop diagnostics (VAs 0x005FBE28, 0x005FBE78, 0x005FBE8C).
    bool stopSoundById(VoiceHandle handle, std::string* outMessage = nullptr) noexcept;

    // Play a cue ID or direct WAV stem through the runtime, emitting authentic
    // SSound::Play / RegisterSound / _GetActualPath diagnostics (VAs 0x005FBF18,
    // 0x005FBEDC, 0x005FBD8C, 0x005FBF40).
    CuePlayResult playCueById(std::string_view cueOrStem,
                              const SpatialSoundParams& params = {},
                              std::string* outMessage = nullptr);

    // Format active queued/playing sound summary matching VA 0x005FC0BC
    // ("------Playing %d Qued sounds ---------"), plus per-voice Volume
    // (0x005FC11C) and (3D) Distance (0x005FC128) lines when supported by backend.
    std::string formatQueuedSounds() const;

    // Format loaded sound bank summary (clip count, total PCM KB, and any
    // cue bindings not loaded in the bank using VA 0x005FC1DC " k] (not loaded [").
    std::string formatSoundBankStatus() const;

    // Format authentic ambient animal emitter name matching VA 0x005FC234
    // ("STAAmbientAnimal%d").
    static std::string formatAmbientAnimalName(std::size_t index);

    // Format authentic `sound` command help text matching VAs 0x005F0770,
    // 0x005F07AC, and 0x005F07DB.
    std::string formatSoundHelp() const;

    // Format authentic `[SDinoSound::Initialize]` diagnostic report matching
    // VAs 0x005FB950, 0x005FB991, 0x005FB9C4, 0x005FBA0C, 0x005FBAD0,
    // 0x005FBAFC, and 0x005FBB50..0x005FBC8C.
    std::string formatSoundInitReport(std::string_view driverName = {}) const;

    // Format authentic `[SDXSound::Cleanup]` and `[SDXSoundBuffer::Cleanup]`
    // diagnostic report matching VAs 0x0060B04C, 0x0060AE88, and 0x0060AED8.
    std::string formatSoundCleanupReport() const;

    // Format authentic `[SDXSound3DListener::Create]` / `[SSound::_Create3DListener]`
    // status matching VAs 0x0060BB04 and 0x005FBF54 plus current listener basis.
    std::string formatListenerStatus() const;

    // Format authentic `SDXSound` driver enumeration report matching VAs
    // 0x0060B2F0 ("Sound drivers enumerated, %d found") and 0x0060B3E4
    // ("SOUND DRIVER FOUND:").
    std::string formatSoundDriversReport() const;

    // Look up a driver index by module name matching VA 0x0060B314 / 0x0060B348.
    // Returns 0 for the active headless software mixer module, or -1 if not found.
    int findDriverIndexByModule(std::string_view moduleName,
                                std::string* outMessage = nullptr) const;

    // Format authentic `SDXSound` 3D HW / card memory capability report matching
    // VAs 0x0060B384 and 0x0060B568..0x0060B65C.
    std::string formatSoundCapsReport() const;

    // Format authentic `SDXSoundBuffer::GetDuration` query for a loaded clip stem,
    // matching VAs 0x0060AF10 and 0x0060AF50 on missing/invalid buffers.
    std::string formatBufferDuration(std::string_view stem) const;

    // Format authentic `SDXSound::SetFormat` report comparing a requested PCM format
    // against the active backend output format (VAs 0x0060B1BC, 0x0060B244).
    // Returns true if the requested format matches the active format (or when omitted).
    bool formatSoundFormatReport(std::uint32_t requestedRate,
                                 std::uint16_t requestedChannels,
                                 std::uint16_t requestedBits,
                                 std::string* outMessage = nullptr) const;

    // Format authentic `SDXSoundBuffer` metadata report for a loaded clip stem,
    // emitting VAs 0x0060AE38 (when sound is disabled) or 0x0060AF10 (when missing).
    bool formatBufferInfo(std::string_view stem, std::string* outMessage = nullptr) const;

    // Format authentic `SWave` format/data diagnostics for a loaded clip stem,
    // emitting VAs 0x0060BE90 / 0x0060C084 when the stem is not loaded.
    bool formatWaveInfo(std::string_view stem, std::string* outMessage = nullptr) const;

    // Format authentic `SWave::Load` diagnostics for a clip stem, emitting
    // VA 0x0060BDD8 ("[SWave::Load] : Unable to open file.(%s)") when missing,
    // VA 0x0060BF80 when format is invalid, or VA 0x0060C148 when PCM data is empty.
    bool formatWaveLoadReport(std::string_view stem, std::string* outMessage = nullptr) const;

    // Format authentic `SWave::ConvertToPCM` status for a clip stem, emitting
    // VA 0x0060C29C / 0x0060C308 / 0x0060C3E8 diagnostics on missing/invalid clips
    // and PCM16 output metadata for loaded clips.
    bool formatWaveConvertReport(std::string_view stem, std::string* outMessage = nullptr) const;

    // Format authentic `SWave` RIFF/WAVE/fmt/data chunk diagnostics for a clip stem,
    // emitting VAs 0x0060BE0C / 0x0060BED8 / 0x0060BFD0 / 0x0060C0D0 / 0x0060C190
    // / 0x0060C1C4 on missing or invalid clips.
    bool formatWaveChunkReport(std::string_view stem, std::string* outMessage = nullptr) const;

    // Resolve a registered map emitter's sound file path matching
    // `[SSoundEmitter::GetSoundFilePath]` (VA 0x0060BCA0) and
    // `[SDinoSound::_GetActualPath]` (VA 0x005FBD8C).
    bool resolveEmitterSoundPath(std::string_view id, std::string* outMessage = nullptr) const;

    // Format authentic `[SSound::Create3DBuffer]` diagnostics for a clip stem,
    // matching VAs 0x005FBF8C, 0x005FBFD8, 0x005FC024, 0x005FC058, and 0x005FC088.
    bool format3DBufferInfo(std::string_view stem, std::string* outMessage = nullptr) const;

    // Headless 3D spatial attenuation/panning probe for a loaded clip stem at
    // (distance, panX) relative to the origin listener. Reports attenuation,
    // constant-power stereo gainL/gainR, millibels, and range vs. 400.0 / 10000.0.
    // Returns false when the clip is missing or distance is negative.
    bool formatSpatialProbe(std::string_view stem,
                            float distance,
                            float panX = 0.0f,
                            std::string* outMessage = nullptr) const;

    // Format a DirectSound error code string matching VA 0x0060B814
    // ("Undefined DirectSound Error").
    std::string formatSoundError(int code) const;

    // Unified console command dispatcher handling:
    //   "sound" / "sound help" / "sound ?"
    //   "sound init [driverName]"
    //   "sound cleanup" / "sound reset"
    //   "sound listener"
    //   "sound drivers" / "sound driver <module>"
    //   "sound caps"
    //   "sound duration <stem>"
    //   "sound format [<rate> <channels> <bits>]"
    //   "sound buffer <stem>"
    //   "sound 3dbuffer <stem>"
    //   "sound probe <stem> <distance> [panX]"
    //   "sound error [code]"
    //   "sound wave <stem>"
    //   "sound waveload <stem>"
    //   "sound waveconvert <stem>"
    //   "sound wavechunks <stem>"
    //   "sound emitterpath <id>"
    //   "SHOW" / "SOUND SHOW"
    //   "SHOWEMITTER" / "SOUND SHOWEMITTER"
    //   "SOUND QUEUED" / "SOUND STATS"
    //   "SOUND LIST" / "SOUNDLIST" / "SOUND BANK" / "SOUNDBANK"
    //   "stopsound" / "SOUND STOP"
    //   "stopsound <id>" / "SOUND STOP <id>"
    //   "playsound <cueOrStem> [x y z] [gain] [loop]" / "SOUND PLAY <cueOrStem> [x y z] [gain] [loop]"
    //   "[set] sound <0|1|on|off>"
    //   "[set] sound3d <0|1|on|off>" / "[set] 3dsound <0|1|on|off>"
    //   "[set] ambisounds <0|1|on|off>"
    //   "[set] ambientanimals <0|1|on|off>" / "[set] ambient_animals <0|1|on|off>"
    //   "mapsound <id> <cueOrStem> <x> <y> <z> [intervalSec] [maxDist] [gain] [animal]"
    //   "mapsoundloop <id> <cueOrStem> <x> <y> <z> [maxDist] [minDist] [gain] [animal]"
    //   "mapsoundactive <id> <0|1|on|off>"
    //   "mapsoundremove <id>" / "mapsounddel <id>"
    //   "mapsoundclear"
    //   "mapsoundcheck"
    // and delegating music/bus/duck commands to AudioBusController.
    bool executeConsoleCommand(std::string_view command, std::string* outMessage = nullptr);

    // Weather ambient loop & thunder helpers (using current listener/area limits).
    bool setWeather(std::string_view elementName, float elementCount);
    float updateWeatherIntensity(float elementCount, IAudioBackend* liveTarget = nullptr) noexcept;
    void stopWeather() noexcept;
    CuePlayResult triggerThunder(float precipLevel, const SpatialSoundParams& params = {});

    // Scene helpers with automatic AreaLimitations soundPct scaling.
    CuePlayResult playDinoCueAt(std::string_view dinoName,
                                DinoCueKind kind,
                                const SpatialSoundParams& params,
                                std::size_t fallbackVariantIndex = 0);

    CuePlayResult playProjectileImpactAt(std::string_view schemeName,
                                         std::string_view material,
                                         const SpatialSoundParams& params);

    void scheduleDinoDeathDrop(std::string_view dinoName,
                               const SpatialSoundParams& params,
                               std::size_t fallbackVariantIndex = 0);

    // Drain and dispatch SDECallBox audio events (Switch, LoopStart, LoopStop, Roar)
    // through backend_ with current AreaLimitations soundPct scaling.
    std::vector<CuePlayResult> dispatchCallBox(pp::hud::CallBoxState& callBox);
    std::vector<CuePlayResult> dispatchCallBoxEvents(
        const std::vector<pp::hud::CallBoxAudioEvent>& events);
    void stopCallBoxLoop() noexcept;
    VoiceHandle activeCallBoxLoop() const noexcept { return callBoxLoopVoice_; }
    float callBoxLoopGain() const noexcept {
        return callBoxLoopVoice_ != kInvalidVoice ? callBoxLoopEffectiveGain_ : 0.0f;
    }

    // Equipped-weapon idle hum loop controls (SDWRail / SDWShrink vtable[17]/[18]).
    void stopWeaponLoop() noexcept;
    void resetHudDispatcher() noexcept { hudDispatcher_.reset(); }
    VoiceHandle activeWeaponLoop() const noexcept { return weaponLoop_.activeVoice(); }
    const std::string& activeWeaponLoopCue() const noexcept { return weaponLoop_.activeCueId(); }
    float weaponLoopGain() const noexcept { return weaponLoop_.effectiveGain(); }
    const WeaponLoopController& weaponLoop() const noexcept { return weaponLoop_; }

    void reset() noexcept;

    IAudioBackend& backend() noexcept { return backend_; }
    AudioBank& bank() noexcept { return bank_; }
    const AudioBank& bank() const noexcept { return bank_; }
    AudioCueTable& cues() noexcept { return cues_; }
    const AudioCueTable& cues() const noexcept { return cues_; }
    ScriptAudioConfig& scriptConfig() noexcept { return scriptConfig_; }
    const ScriptAudioConfig& scriptConfig() const noexcept { return scriptConfig_; }
    WeatherAudioController& weather() noexcept { return weather_; }
    const WeatherAudioController& weather() const noexcept { return weather_; }
    ScheduledSoundQueue& scheduler() noexcept { return scheduler_; }
    const ScheduledSoundQueue& scheduler() const noexcept { return scheduler_; }
    AudioBusController& buses() noexcept { return buses_; }
    const AudioBusController& buses() const noexcept { return buses_; }
    const ListenerState& listener() const noexcept { return listener_; }
    const pp::hud::AreaLimitations& areaLimitations() const noexcept { return areaLimits_; }
    const SoundRuntimeStats& stats() const noexcept { return stats_; }

    std::size_t boundScriptCues() const noexcept { return boundScriptCues_; }
    std::size_t boundProjectileCues() const noexcept { return boundProjectileCues_; }
    std::size_t boundPlayerCues() const noexcept { return boundPlayerCues_; }
    std::size_t boundWeaponCues() const noexcept { return boundWeaponCues_; }
    std::size_t boundWorldUiCues() const noexcept { return boundWorldUiCues_; }
    std::size_t boundResidualCues() const noexcept { return boundResidualCues_; }
    CueCoverageReport auditCueCoverage() const { return auditBankCueCoverage(bank_, cues_); }

private:
    float ambientGainScale() const noexcept;
    float sfxGainScale() const noexcept;
    SpatialSoundParams scaleParams(SpatialSoundParams params,
                                   AudioBus bus = AudioBus::Sfx) const noexcept;
    bool isCulledBy400(const SpatialSoundParams& scaled,
                       float* outDistance = nullptr) const noexcept;
    void syncActiveEmitterCount() noexcept;
    void updateEmitters(double dtSec,
                        IAudioBackend* liveTarget,
                        std::vector<CuePlayResult>& outResults);
    CuePlayResult playEmitterSound(AmbientEmitter& emitter,
                                   const SpatialSoundParams& scaled);

    IAudioBackend& backend_;
    AudioBusController buses_;
    AudioBank bank_;
    AudioCueTable cues_;
    ScriptAudioConfig scriptConfig_;
    WeatherAudioController weather_;
    HudAudioDispatcher hudDispatcher_;
    WeaponLoopController weaponLoop_;
    ScheduledSoundQueue scheduler_;
    std::vector<AmbientEmitter> emitters_;
    std::vector<VoiceHandle> recentNonWeaponVoices_;
    VoiceHandle callBoxLoopVoice_ = kInvalidVoice;
    float callBoxLoopEffectiveGain_ = 0.0f;
    ListenerState listener_{};
    pp::hud::AreaLimitations areaLimits_{};
    SoundRuntimeStats stats_{};
    std::size_t boundScriptCues_ = 0;
    std::size_t boundProjectileCues_ = 0;
    std::size_t boundPlayerCues_ = 0;
    std::size_t boundWeaponCues_ = 0;
    std::size_t boundWorldUiCues_ = 0;
    std::size_t boundResidualCues_ = 0;
    bool soundEnabled_ = true;
    bool sound3DEnabled_ = true;
    int sound3DResolution_ = 1; // PLACEHOLDER: pending PrimalPrey.exe parity
    bool sound3DSoftware_ = true;
    AttenuationModel attenuationModel_ = AttenuationModel::InverseClamped;
    bool cull3DAt400_ = false;
    bool ambientSoundsEnabled_ = true;
    bool ambientAnimalsEnabled_ = true;
};

} // namespace pp::audio
