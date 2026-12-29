#include "Updates.h"

#if JUCE_WINDOWS
 #define NOMINMAX
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>
 #include <string>
#endif

namespace phoqer::updates
{
juce::String currentVersion() { return JucePlugin_VersionString; }

bool newer(const juce::String& candidate, const juce::String& than)
{
    juce::StringArray a, b;
    a.addTokens(candidate.trim(), ".", {});
    b.addTokens(than.trim(), ".", {});
    for (int i = 0; i < juce::jmax(a.size(), b.size()); ++i)
    {
        const int x = a[i].getIntValue(), y = b[i].getIntValue();
        if (x != y) return x > y;
    }
    return false;
}

juce::String manifestUrl()
{
    return juce::SystemStats::getEnvironmentVariable("PHOQER_UPDATE_URL", "https://lewonn.com/updates.json");
}

Found parse(const juce::var& m, bool kyraxUnlocked, const juce::String& kyraxHave)
{
    Found f;
    if (! m.isObject()) return f;
    f.reached = true;
    const auto notes = [](const juce::var& list)
    {
        juce::StringArray out;
        if (auto* a = list.getArray())
            for (const auto& line : *a)
                if (out.size() < 3) out.add(line.toString().toUpperCase().substring(0, 34));
        return out;
    };
    const auto p = m["phoqer"];
    f.phoqer.version = p["version"].toString();
    f.phoqer.notes = notes(p["notes"]);
   #if JUCE_WINDOWS
    f.phoqer.url = p["windows"]["url"].toString();
    f.phoqer.sha256 = p["windows"]["sha256"].toString().toLowerCase();
    f.phoqer.size = static_cast<juce::int64>(p["windows"]["size"]);
   #endif
    f.phoqer.page = p["mac"]["page"].toString();
    // Windows needs a download it can check; a Mac only needs the page.
   #if JUCE_WINDOWS
    // Only from lewonn's own GitHub releases (or the local test server): a changed update file can't point elsewhere.
    const bool usable = f.phoqer.url.startsWith("https://github.com/lew0nn/") || f.phoqer.url.startsWith("http://127.0.0.1:");
    f.phoqerNewer = newer(f.phoqer.version, currentVersion()) && usable && f.phoqer.sha256.length() == 64 && f.phoqer.size > 0;
   #else
    f.phoqerNewer = newer(f.phoqer.version, currentVersion()) && f.phoqer.page.startsWithIgnoreCase("https://");
   #endif
    const auto k = m["kyrax"];
    f.kyrax.version = k["version"].toString();
    f.kyrax.notes = notes(k["notes"]);
    f.kyrax.page = k["page"].toString();
    f.kyraxNewer = kyraxUnlocked && newer(f.kyrax.version, kyraxHave) && f.kyrax.page.startsWithIgnoreCase("https://");
    return f;
}

Found check(bool kyraxUnlocked, const juce::String& kyraxHave)
{
    int status = 0;
    auto stream = juce::URL(manifestUrl()).createInputStream(juce::URL::InputStreamOptions(juce::URL::ParameterHandling::inAddress)
                                                                 .withConnectionTimeoutMs(8000)
                                                                 .withStatusCode(&status)
                                                                 .withExtraHeaders("Cache-Control: no-cache"));
    Found f;
    if (stream == nullptr || status >= 400)
    {
        f.problem = status >= 400 ? Found::Problem::missing : Found::Problem::offline;
        return f;
    }
    f = parse(juce::JSON::parse(stream->readEntireStreamAsString()), kyraxUnlocked, kyraxHave);
    if (! f.reached) f.problem = Found::Problem::unreadable;
    return f;
}

juce::File downloadFolder()
{
    return juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("PHOQER-update");
}

bool verify(const juce::File& installer, const Release& r)
{
    const bool ok = installer.existsAsFile() && installer.getSize() == r.size
                 && juce::SHA256(installer).toHexString().toLowerCase() == r.sha256;
    if (! ok) installer.deleteFile();
    return ok;
}

juce::String installArguments(const juce::File& appFolder, const juce::File& vst3Folder)
{
    // PowerShell single-quoted items: a ' inside a path is doubled
    const auto item = [](const juce::String& name, const juce::File& f) { return ",'/" + name + "=\"" + f.getFullPathName().replace("'", "''") + "\"'"; };
    // An update never adds the desktop shortcut (a first install still offers it).
    juce::String args = "'/SP-','/SILENT','/MERGETASKS=\"!desktopicon\"'";
    if (appFolder != juce::File() && appFolder.isDirectory()) args << item("DIR", appFolder);
    if (vst3Folder != juce::File() && vst3Folder.getChildFile("PHOQER.vst3").isDirectory()) args << item("VST3DIR", vst3Folder);
    return args;
}

juce::String installScript(const juce::File& installer, const juce::String& sha256, juce::int64 waitForProcess, const juce::File& reopen,
                           const juce::File& appFolder, const juce::File& vst3Folder)
{
    const auto quote = [](const juce::String& s) { return "'" + s.replace("'", "''") + "'"; };
    // Wait for this process to close; then check the installer's fingerprint again right before running it: the download
    // was checked when it arrived, but it may sit in %TEMP% for hours, and a file swapped meanwhile must never run as admin.
    juce::String script = "Wait-Process -Id " + juce::String(waitForProcess) + " -ErrorAction SilentlyContinue; "
                          "$f = " + quote(installer.getFullPathName()) + "; "
                          "$h = (Get-FileHash -Algorithm SHA256 -LiteralPath $f -ErrorAction SilentlyContinue).Hash; "
                          "if ($h -ne '" + sha256.toUpperCase() + "') { Remove-Item -LiteralPath $f -Force -ErrorAction SilentlyContinue } "
                          "else { Start-Process -Wait -FilePath $f -ArgumentList " + installArguments(appFolder, vst3Folder) + " }";
    if (reopen != juce::File())
        script << "; Start-Process -FilePath " << quote(reopen.getFullPathName());     // PHOQER opens again either way
    return script;
}

juce::int64 processId()
{
   #if JUCE_WINDOWS
    return static_cast<juce::int64>(GetCurrentProcessId());
   #else
    return 0;
   #endif
}

bool isRunning(juce::int64 process)
{
   #if JUCE_WINDOWS
    const auto handle = process > 0 ? OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(process)) : nullptr;
    if (handle == nullptr) return false;
    const bool running = WaitForSingleObject(handle, 0) == WAIT_TIMEOUT;
    CloseHandle(handle);
    return running;
   #else
    juce::ignoreUnused(process);
    return false;
   #endif
}

bool installWhenClosed(const juce::File& installer, const juce::String& sha256, bool reopenThisApp, const juce::File& appFolder, const juce::File& vst3Folder)
{
   #if JUCE_WINDOWS
    if (sha256.length() != 64 || ! sha256.containsOnly("0123456789abcdefABCDEF")) return false;
    const auto app = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
    const auto script = installScript(installer, sha256, static_cast<juce::int64>(GetCurrentProcessId()), reopenThisApp ? app : juce::File(), appFolder, vst3Folder);
    const auto powershell = juce::File::getSpecialLocation(juce::File::windowsSystemDirectory).getChildFile("WindowsPowerShell\\v1.0\\powershell.exe");
    // Started with no console at all (CREATE_NO_WINDOW): -WindowStyle Hidden alone still flashed one for a moment.
    std::wstring command { ("\"" + powershell.getFullPathName() + "\" -NoProfile -WindowStyle Hidden -ExecutionPolicy Bypass -Command \""
                            + script.replace("\"", "\\\"") + "\"").toWideCharPointer() };
    STARTUPINFOW startup {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process {};
    if (! CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process))
        return false;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
   #else
    juce::ignoreUnused(installer, sha256, reopenThisApp, appFolder, vst3Folder);
    return false;
   #endif
}
}
