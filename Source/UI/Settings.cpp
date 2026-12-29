#include "Settings.h"

namespace phoqer::ui
{
namespace
{
UiSettings* instance = nullptr;
}

UiSettings& UiSettings::get()
{
    if (instance == nullptr) instance = new UiSettings();
    return *instance;
}

UiSettings::~UiSettings()
{
    file->saveIfNeeded();
    instance = nullptr;
}

UiSettings::UiSettings()
{
    juce::PropertiesFile::Options options;
    options.applicationName = "PHOQER";
    options.folderName = "PHOQER";
   #if JUCE_LINUX || JUCE_BSD
    options.folderName = "~/.config/PHOQER";
   #endif
    options.filenameSuffix = ".settings";
    options.osxLibrarySubFolder = "Application Support";
    options.millisecondsBeforeSaving = 500;
   #if JUCE_WINDOWS
    // PHOQER.settings here is the standalone app's own file, which it writes last when it closes: sharing it lost
    // every change made in the editor. The first start takes over what was saved there.
    const auto appFile = options.getDefaultFile();
    options.applicationName = "PHOQER-ui";
    if (! options.getDefaultFile().existsAsFile()) appFile.copyFileTo(options.getDefaultFile());
   #endif
    file = std::make_unique<juce::PropertiesFile>(options);
}

// The app and a DAW share this file, each with its own copy in memory, and JUCE writes it whole: what the other one
// changed is taken over before a value of ours goes in.
void UiSettings::set(const char* key, const juce::var& value)
{
    if (! file->needsToBeSaved()) file->reload();
    file->setValue(key, value);
}

float UiSettings::zoom() const { return juce::jlimit(0.75f, 4.0f, static_cast<float>(file->getDoubleValue("zoom", 1.0))); }
void UiSettings::setZoom(float z) { set("zoom", static_cast<double>(z)); }
juce::String UiSettings::voiceOrder() const
{
    const auto order = file->getValue("voiceOrder", "0123");
    for (const auto c : juce::String("0123")) if (order.indexOfChar(c) < 0 || order.length() != 4) return "0123";     // not all four: the default
    return order;
}
void UiSettings::setVoiceOrder(const juce::String& order) { set("voiceOrder", order); }
int UiSettings::roomMovement() const { return juce::jlimit(0, 3, file->getIntValue("roomMovement", 0)); }
void UiSettings::setRoomMovement(int m) { set("roomMovement", m); }
bool UiSettings::roomsWereSlow() const { return file->getBoolValue("roomsWereSlow", false); }
void UiSettings::setRoomsWereSlow(bool b) { set("roomsWereSlow", b); }
bool UiSettings::startFullscreen() const { return file->getBoolValue("startFullscreen", false); }
void UiSettings::setStartFullscreen(bool b) { set("startFullscreen", b); }
bool UiSettings::checkUpdatesDaily() const { return file->getBoolValue("checkUpdatesDaily", true); }
void UiSettings::setCheckUpdatesDaily(bool b) { set("checkUpdatesDaily", b); }
juce::int64 UiSettings::lastUpdateCheck() const { return file->getValue("lastUpdateCheck", "0").getLargeIntValue(); }
void UiSettings::setLastUpdateCheck(juce::int64 t) { set("lastUpdateCheck", juce::String(t)); }
juce::String UiSettings::appFolder() const { return file->getValue("appFolder"); }
void UiSettings::setAppFolder(const juce::String& f) { if (f != appFolder()) set("appFolder", f); }
juce::String UiSettings::vst3Folder() const { return file->getValue("vst3Folder"); }
void UiSettings::setVst3Folder(const juce::String& f) { if (f != vst3Folder()) set("vst3Folder", f); }
juce::String UiSettings::pendingUpdate() const { return file->getValue("pendingUpdate"); }
juce::int64 UiSettings::pendingUpdateBy() const { return file->getValue("pendingUpdateBy", "0").getLargeIntValue(); }
void UiSettings::setPendingUpdate(const juce::String& v, juce::int64 process)
{
    set("pendingUpdateBy", juce::String(process));
    set("pendingUpdate", v);
    file->saveIfNeeded();     // saved now: the app quits next
}
bool UiSettings::showKeys() const { return file->getBoolValue("showKeys", true); }
void UiSettings::setShowKeys(bool b) { set("showKeys", b); }
}
