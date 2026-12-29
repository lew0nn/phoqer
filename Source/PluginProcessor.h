#pragma once

#include <JuceHeader.h>

#include "Core/MidiEvent.h"
#include "Core/PhoqerEngine.h"
#include "DSP/Metronome.h"
#include "RoomReverb.h"
#include "VoiceSelection.h"

#include "UI/Recorder.h"

#include <array>
#include <atomic>

class PhoqerAudioProcessor final : public juce::AudioProcessor, private juce::AsyncUpdater
{
public:
    PhoqerAudioProcessor();
    ~PhoqerAudioProcessor() override { cancelPendingUpdate(); }

    void prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;
    void processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return rooms.tailSeconds() + phoqer::SealVoice::releaseSeconds(0.0f, release->load()); }     // SPACE at full: 4 s in CAVE, longer UNDER ICE; then a chosen RELEASE

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return "Default"; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destinationData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState& getParameters() noexcept { return parameters; }
    const phoqer::TelemetryPublisher& getTelemetry() const noexcept { return engine.getTelemetry(); }

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    // Notes played from the editor's on-screen piano and computer keyboard; merged into each block.
    juce::MidiKeyboardState& getKeyboardState() noexcept { return keyboardState; }
    // TOOLS > PANIC: every voice on every channel is released at the start of the next block.
    void panic() noexcept { panicRequested.store(true, std::memory_order_relaxed); }
    // The UI secret: fed, the seal sings the fish; overfed, it belches.
    void feedSeal(bool overfed = false) noexcept
    {
        (overfed ? belchRequested : fedRequested).store(true, std::memory_order_relaxed);
    }

    // Records the output to WAV for the editor's REC button.
    phoqer::ui::Recorder& getRecorder() noexcept { return recorder; }
    // What the seal is singing, for the portrait's status bar: the last note played, its MIDI velocity,
    // and whether any voice is still sounding.
    int getLastNote() const noexcept { return lastNote.load(std::memory_order_relaxed); }
    int getLastVelocity() const noexcept { return lastVelocity.load(std::memory_order_relaxed); }
    bool isSinging() const noexcept { return singing.load(std::memory_order_relaxed); }
    double getLoad() const { return loadMeasurer.getLoadAsProportion(); }     // how much of its time the sound needs, 1 = all of it
    float getMetronomeBeats() const noexcept { return metronomeBeats.load(std::memory_order_relaxed); }
    int getMetronomeBeatsPerBar() const noexcept { return 2 + static_cast<int>(metronomeBeatsPerBar->load(std::memory_order_relaxed)); }
    int getCountInBars() const noexcept { return static_cast<int>(countIn->load(std::memory_order_relaxed)); }

    // ARP.EXE's step lanes (VEL, GATE and rests per step). They live in the state as the text "arpLanes", so songs
    // and presets keep them; the audio thread reads a lock-free copy. canonicalArpLanes: any text (empty = all full)
    // in the one form saveArpLanes() writes, so two texts compare equal exactly when the lanes are the same.
    phoqer::ArpLaneStep getArpLane(int step) const noexcept;
    void setArpLane(int step, phoqer::ArpLaneStep) noexcept;
    void arpLanesEdited();                                   // an edit finished: the host marks the song as changed
    void loadArpLanes(const juce::String& text);
    juce::String saveArpLanes() const;
    static juce::String canonicalArpLanes(const juce::String& text);
    int getPlayingArpLane() const noexcept { return playingArpLane.load(std::memory_order_relaxed); }

    // KYRAX: the paid voice, its unlock, songs' snapshots and undo tokens (VoiceSelection.h).
    VoiceSelection& getVoices() noexcept { return voices; }
    const VoiceSelection& getVoices() const noexcept { return voices; }

private:
    void translateMidi(const juce::MidiBuffer& midiMessages) noexcept;
    static std::atomic<float>* requireParameter(juce::AudioProcessorValueTreeState& state,
                                                const char* id);

    RoomReverb rooms;                               // SPACE's other rooms, played inside the engine
    phoqer::PhoqerEngine engine;
    std::array<phoqer::MidiEvent, 256> midiEvents {};
    int midiEventCount = 0;
    juce::MidiKeyboardState keyboardState;
    std::atomic<bool> panicRequested { false };
    std::atomic<bool> fedRequested { false }, belchRequested { false };
    phoqer::ui::Recorder recorder;
    phoqer::Metronome metronome;
    std::atomic<float> metronomeBeats { 0.0f };     // for the swinging metronome button
    std::atomic<int> lastNote { -1 }, lastVelocity { 0 };
    std::atomic<bool> singing { false };
    juce::AudioProcessLoadMeasurer loadMeasurer;
    bool wasCountingIn = false;                     // audio thread only
    bool bypassed = false;                          // audio thread only
    double lastBlockAt = 0;                         // audio thread only: the wall clock in ms
    juce::Optional<int64_t> nextSongSample;         // audio thread only: where the song goes on, empty while it stands still
    // Each step packed: VEL and GATE in thousandths (10 bits each), then the rest bit. 1000 | 1000 << 10 = full.
    std::array<std::atomic<uint32_t>, phoqer::arpLaneSteps> arpLanes {};
    std::atomic<int> playingArpLane { -1 };

    juce::AudioProcessorValueTreeState parameters;
    std::atomic<float>* boom = nullptr;
    std::atomic<float>* air = nullptr;
    std::atomic<float>* bark = nullptr;
    std::atomic<float>* vowel = nullptr;
    std::atomic<float>* space = nullptr;
    std::atomic<float>* tide = nullptr;
    std::atomic<float>* detune = nullptr;
    std::atomic<float>* output = nullptr;
    std::atomic<float>* character = nullptr;
    std::atomic<float>* behavior = nullptr;
    std::atomic<float>* standaloneTempo = nullptr;
    std::atomic<float>* glide = nullptr;
    std::atomic<float>* wailBend = nullptr;
    std::atomic<float>* wailHold = nullptr;
    std::atomic<float>* bendRange = nullptr;
    std::atomic<float>* modTarget = nullptr;
    std::atomic<float>* mono = nullptr;
    std::atomic<float>* metronomeEnabled = nullptr;
    std::atomic<float>* metronomeVolume = nullptr;
    std::atomic<float>* metronomeBeatsPerBar = nullptr;
    std::atomic<float>* metronomeAccent = nullptr;
    std::atomic<float>* metronomeSound = nullptr;
    std::atomic<float>* countIn = nullptr;
    std::atomic<float>* yap = nullptr;
    std::atomic<float>* nitro = nullptr;
    std::array<std::atomic<float>*, phoqer::nitroNotes> nitroNote {}, nitroLevel {};
    std::atomic<float>* nitroWidth = nullptr;
    std::atomic<float>* nitroStrum = nullptr;
    std::atomic<float>* nitroDetune = nullptr;
    std::atomic<float>* arp = nullptr;
    std::atomic<float>* arpRate = nullptr;
    std::atomic<float>* arpPattern = nullptr;
    std::atomic<float>* arpHold = nullptr;
    std::atomic<float>* arpGate = nullptr;
    std::atomic<float>* arpSwing = nullptr;
    std::atomic<float>* arpOctaves = nullptr;
    std::atomic<float>* attack = nullptr;
    std::atomic<float>* release = nullptr;
    std::atomic<float>* honkSpeed = nullptr;
    std::atomic<float>* barkSpeed = nullptr;
    std::atomic<float>* room = nullptr;
    std::atomic<float>* roomLength = nullptr;
    std::atomic<float>* roomTone = nullptr;
    std::atomic<float>* roomWidth = nullptr;
    std::atomic<float>* roomDuck = nullptr;
    VoiceSelection voices { *this, parameters };     // after the parameters it reads
    // A song's voice choice restored off the main thread (some hosts load songs on a worker thread)
    // waits here and is applied on the main thread, where the licence and voice files are read.
    void handleAsyncUpdate() override;
    juce::CriticalSection pendingLock;
    juce::String pendingSelection;
    bool selectionPending = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PhoqerAudioProcessor)
};
