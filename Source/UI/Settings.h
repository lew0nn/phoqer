#pragma once

#include <JuceHeader.h>

namespace phoqer::ui
{
// The editor's own preferences (view size and layout), shared by the standalone app and the plugin
// and kept in the user's application-data folder: PHOQER/PHOQER-ui.settings on Windows (PHOQER.settings
// there is the standalone app's own), PHOQER/PHOQER.settings elsewhere. Created on first
// use and deleted with JUCE's other singletons (its save timer must not outlive the message thread).
class UiSettings final : private juce::DeletedAtShutdown
{
public:
    ~UiSettings() override;
    static UiSettings& get();

    float zoom() const;                    // 1.0 = 100%
    void setZoom(float);
    bool startFullscreen() const;
    void setStartFullscreen(bool);
    bool showKeys() const;
    void setShowKeys(bool);
    // The quick bar's order: the four voices (0 BURP .. 3 KYRAX) as you put them in it, the same for every song.
    juce::String voiceOrder() const;
    // What the seals wore in the rooms the last time PHOQER ran, so nobody wears the same twice in a row.
    // VIEW > ROOM MOVEMENT: 0 AUTO, 1 FULL, 2 MINIMAL, 3 OFF; and whether AUTO found this PC too slow the last time.
    int roomMovement() const;
    void setRoomMovement(int);
    bool roomsWereSlow() const;
    void setRoomsWereSlow(bool);
    // HELP > CHECK EVERY DAY, and when PHOQER last read lewonn.com's update file (seconds since 1970).
    bool checkUpdatesDaily() const;
    void setCheckUpdatesDaily(bool);
    juce::int64 lastUpdateCheck() const;
    void setLastUpdateCheck(juce::int64);
    void setVoiceOrder(const juce::String&);
    // Where the standalone app and the VST3 were last run from, so an update replaces each copy where it is.
    juce::String appFolder() const;
    void setAppFolder(const juce::String&);
    juce::String vst3Folder() const;
    void setVst3Folder(const juce::String&);
    // The version an update was about to install (set on INSTALL NOW): still older on the next start means it didn't go in.
    // Together with the program that waits to be closed for it: while that one runs, nothing went wrong yet.
    juce::String pendingUpdate() const;
    juce::int64 pendingUpdateBy() const;
    void setPendingUpdate(const juce::String&, juce::int64 process = 0);

private:
    UiSettings();
    void set(const char* key, const juce::var&);
    std::unique_ptr<juce::PropertiesFile> file;
};
}
