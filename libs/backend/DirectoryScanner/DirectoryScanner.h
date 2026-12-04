#pragma once

#include <wx/wx.h>

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

#include "DirectoryScannerEvent.h"

struct ScanOptions {
    std::vector<std::string> extensions;
    bool showHiddenFiles = false;
};

wxDECLARE_EVENT(wxEVT_DIRECTORY_SCAN_COMPLETE, DirectoryScannerEvent);

class DirectoryScanner {
   public:
    DirectoryScanner();
    ~DirectoryScanner();
    /// Returns the request ID that will be included in the completion event.
    std::uint64_t StartScan(const wxFileName& fileName, const ScanOptions& options, wxEvtHandler* eventTarget);
    void CancelScan();
    bool IsScanning() const;
    static std::vector<FileEntry> SortEntries(const std::vector<FileEntry>& entries);

   private:
    // Plain std::thread + atomic flag instead of std::jthread/std::stop_token:
    // Apple's libc++ only ships jthread from Xcode 26.4, too new to require.
    std::thread m_workerThread;
    std::atomic<bool> m_stopRequested{false};
    std::atomic<bool> m_isScanning{false};
    std::uint64_t m_lastRequestId = 0;
    void ScanThreadLogic(const wxFileName& fileName, const ScanOptions& options, wxEvtHandler* eventTarget,
                         std::uint64_t requestId);
};
