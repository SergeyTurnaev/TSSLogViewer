// SPDX-License-Identifier: MIT
#include "updatecore.h"
#include <functional>
#include <iostream>
#include <stdexcept>
#include <shellapi.h>
using namespace tss::update;
void check(bool ok) { if (!ok) throw std::runtime_error("Test assertion failed"); }
void rejects(const std::function<void()>& fn) { bool failed = false; try { fn(); } catch (...) { failed = true; } check(failed); }
// Имитируем ярлык: приложение получает наследуемый дескриптор блокировки.
// Наблюдатель должен остаться запущенным, пока установщик берёт файл монопольно.
void testWatcherLock() {
    const auto exe = executablePath();
    const auto token = std::to_string(GetCurrentProcessId());
    const auto eventName = "TSSWatcherReady" + token;
    Handle ready(CreateEventA(nullptr, TRUE, FALSE, eventName.c_str()));
    check(ready.valid());
    const auto root = exe.parent_path() / ("watch test " + token);
    const auto lockPath = root / UseLock;
    check(fs::create_directory(root));
    {
        Handle lock(CreateFileW(lockPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        check(lock.valid() && SetHandleInformation(lock.value, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT));
        startWatcher(exe, root, std::to_wstring(GetCurrentProcessId()), L"TSSLogViewer.exe");
    }
    check(WaitForSingleObject(ready.value, 5000) == WAIT_OBJECT_0);
    {
        Handle exclusive(CreateFileW(lockPath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        ResetEvent(ready.value);
        check(exclusive.valid());
    }
    fs::remove(lockPath);
    fs::remove(root);
}
int main(int argc, char** argv) {
    try {
        if (argc == 5 && std::string(argv[1]) == "--watch") {
            Handle ready(OpenEventA(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, ("TSSWatcherReady" + std::string(argv[3])).c_str()));
            check(ready.valid() && SetEvent(ready.value));
            for (int i = 0; i < 1000 && WaitForSingleObject(ready.value, 0) == WAIT_OBJECT_0; ++i) Sleep(10);
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--verify") { auto m = verifyManifest(readFile(fs::u8path(argv[2]))); std::cout << m.product << ' ' << m.sequence << '\n'; return 0; }
        testWatcherLock();
        for (const char* name : {"../escape", "/root", "a//b", "A/../b", "a\\b", "a:b", "CON.txt", "folder/NUL", "aux.dll", "COM1.txt", "TSSUpdate.lock", "TSSUpdate.manifest", "unins000.exe", ".tss-update/a", "a./b", "trailing."}) check(!validPath(name));
        for (const char* name : {"Qt6Core.dll", "platforms/qwindows.dll", "Source/TSSLogViewer-source.zip", "license-zh_TW.txt"}) check(validPath(name));
        check(compareVersion("26.10", "26.9") > 0); check(compareVersion("26.2.0", "26.2") == 0); check(compareVersion("26.1.99", "26.2") < 0);
        check(!validVersion("26.2beta")); check(!validVersion("1.65536"));
        std::string body = "TSSUPDATER/1\nproduct=tss-viewer-windows-x64\nsequence=100\nexpires=9999999999\nversion=26.2\nviewerVersion=26.2\nruntime=0.0\nnotes=dGVzdA==\n";
        const std::string hash(64, '0');
        for (const char* name : {"TSSLogViewer.exe", "TSSUpdater.exe", "VERSION.txt"}) body += "file\t1\t" + hash + "\t" + name + "\n";
        check(parseManifest(body).files.size() == 3);
        auto emptyNotes = body;
        emptyNotes.replace(emptyNotes.find("dGVzdA=="), 8, "");
        check(parseManifest(emptyNotes).notes.empty());
        rejects([&] { parseManifest(body + "file\t1\t" + hash + "\ttsslogviewer.exe\n"); });
        rejects([&] { parseManifest(body + "file\t1\t" + hash + "\tTSSUpdater.exe/child\n"); });
        rejects([&] { parseManifest(body + "file\t1\t" + hash + "\t../outside\n"); });
        rejects([&] { parseManifest(body + "file\t4294967296\t" + hash + "\tlarge.dll\n"); });
        rejects([&] { verifyManifest("invalid\n" + body); });
        check(hashBytes("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
        for (const std::wstring value : {L"", L"D:\\Logs with spaces\\ride.tsslog", L"\"nested quoted path\"", L"C:\\trailing\\"}) {
            int count = 0;
            const auto command = L"test.exe " + quote(value);
            auto parsed = CommandLineToArgvW(command.c_str(), &count);
            check(parsed && count == 2 && parsed[1] == value);
            LocalFree(parsed);
        }
        std::cout << "Protocol, path validation, versions and SHA-256 checks passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
