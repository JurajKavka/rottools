#include "PlatformFs.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <ctime>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>
#include <unordered_set>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <shobjidl.h>
#include <windows.h>
#include <winioctl.h>

#include <cwchar>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#if defined(__APPLE__)
#include <copyfile.h>
#include <sys/clonefile.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/stdio.h>
#elif defined(__linux__)
#include <linux/fs.h>
#include <sys/ioctl.h>
#include <sys/statfs.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#if defined(ROTTOOLS_HAVE_GIO)
#include <gio/gio.h>
#endif
#endif

namespace AsyncFileManager::Platform {
namespace {

namespace fs = std::filesystem;

constexpr std::uintmax_t kFat32MaxFileSize = 4'294'967'295ULL;
constexpr std::uint32_t kFatTimestampResolutionNs = 2'000'000'000U;
constexpr std::size_t kLocalCopyChunkBytes = 1024U * 1024U;
constexpr std::size_t kRemovableCopyChunkBytes = 256U * 1024U;
constexpr std::uintmax_t kPeriodicFlushIntervalBytes = 4ULL * 1024ULL * 1024ULL;

std::string ToLowerAscii(std::string value) {
    std::ranges::transform(value, value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

fs::path FindExistingAncestor(const fs::path& input) {
    std::error_code ec;
    fs::path current = input.empty() ? fs::current_path(ec) : fs::absolute(input, ec);
    if (ec || current.empty()) {
        current = fs::path{"."};
    }

    while (!current.empty()) {
        std::error_code statusEc;
        const fs::file_status st = fs::symlink_status(current, statusEc);
        if (!statusEc && fs::exists(st)) {
            return current;
        }
        const fs::path parent = current.parent_path();
        if (parent == current || parent.empty()) {
            break;
        }
        current = parent;
    }
    return fs::path{"."};
}

#if !defined(_WIN32)
bool RequiresWindowsStyleNameRules(FilesystemKind kind) noexcept {
    return kind == FilesystemKind::Fat || kind == FilesystemKind::ExFat || kind == FilesystemKind::Ntfs ||
           kind == FilesystemKind::NetworkSmb;
}
#endif

bool IsReservedDosBaseName(const std::string& rawLeaf) {
    const std::size_t dotPos = rawLeaf.find('.');
    std::string stem = (dotPos == std::string::npos) ? rawLeaf : rawLeaf.substr(0, dotPos);
    while (!stem.empty() && (stem.back() == ' ' || stem.back() == '.')) {
        stem.pop_back();
    }
    stem = ToLowerAscii(stem);

    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" || stem == "conin$" || stem == "conout$") {
        return true;
    }
    if (stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) && stem[3] >= '1' && stem[3] <= '9') {
        return true;
    }
    return false;
}

void ApplyFilesystemDefaults(FilesystemKind kind, VolumeCapabilities& caps) {
    switch (kind) {
        case FilesystemKind::Fat:
            caps.caseSensitive = false;
            caps.casePreserving = true;
            caps.supportsSymlinks = false;
            caps.supportsHardLinks = false;
            caps.supportsPermissions = false;
            caps.supportsCopyOnWrite = false;
            caps.maxFileSize = kFat32MaxFileSize;
            caps.timestampResolutionNs = kFatTimestampResolutionNs;
            break;
        case FilesystemKind::ExFat:
            caps.caseSensitive = false;
            caps.casePreserving = true;
            caps.supportsSymlinks = false;
            caps.supportsHardLinks = false;
            caps.supportsPermissions = false;
            caps.supportsCopyOnWrite = false;
            caps.timestampResolutionNs = 10'000'000U;  // 10 ms resolution on exFAT
            break;
        case FilesystemKind::Ntfs:
            caps.caseSensitive = false;
            caps.casePreserving = true;
            caps.supportsPermissions = false;
            caps.timestampResolutionNs = 100U;  // 100 ns intervals on NTFS
            break;
        case FilesystemKind::Apfs:
            caps.supportsCopyOnWrite = true;
            break;
        case FilesystemKind::Btrfs:
        case FilesystemKind::Xfs:
            caps.supportsCopyOnWrite = true;
            break;
        case FilesystemKind::NetworkSmb:
            caps.network = true;
            caps.supportsHardLinks = false;
            caps.supportsPermissions = false;
            break;
        case FilesystemKind::NetworkNfs:
            caps.network = true;
            break;
        default:
            break;
    }
}

FilesystemKind ClassifyFilesystemName(const std::string& rawName) {
    const std::string name = ToLowerAscii(rawName);
    if (name == "apfs") {
        return FilesystemKind::Apfs;
    }
    if (name == "hfs" || name == "hfs+" || name == "hfsplus") {
        return FilesystemKind::HfsPlus;
    }
    if (name == "msdos" || name == "vfat" || name == "fat" || name == "fat12" || name == "fat16" || name == "fat32") {
        return FilesystemKind::Fat;
    }
    if (name == "exfat" || name == "fuse.exfat") {
        return FilesystemKind::ExFat;
    }
    if (name == "ntfs" || name == "ntfs3" || name == "ntfs-3g" || name == "fuse.ntfs" || name == "fuse.ntfs-3g" ||
        name == "fuseblk") {
        return FilesystemKind::Ntfs;
    }
    if (name == "ext2" || name == "ext3" || name == "ext4") {
        return FilesystemKind::Ext;
    }
    if (name == "xfs") {
        return FilesystemKind::Xfs;
    }
    if (name == "btrfs") {
        return FilesystemKind::Btrfs;
    }
    if (name == "zfs") {
        return FilesystemKind::Zfs;
    }
    if (name == "smbfs" || name == "cifs" || name == "smb" || name == "smb2" || name == "smb3") {
        return FilesystemKind::NetworkSmb;
    }
    if (name == "nfs" || name == "nfs3" || name == "nfs4") {
        return FilesystemKind::NetworkNfs;
    }
    if (name == "tmpfs" || name == "ramfs") {
        return FilesystemKind::Tmpfs;
    }
    if (name.starts_with("fuse") || name.find("fuse") != std::string::npos || name == "sshfs") {
        return FilesystemKind::Fuse;
    }
    if (name.empty()) {
        return FilesystemKind::Unknown;
    }
    return FilesystemKind::Other;
}

bool ShouldSyncPeriodically(const VolumeInfo& volume, DurabilityMode mode) noexcept {
    if (mode == DurabilityMode::StrictSync) {
        return true;
    }
    if (mode == DurabilityMode::Buffered) {
        return false;
    }
    return volume.capabilities.removable || volume.capabilities.ejectable || volume.capabilities.network;
}

#if !defined(_WIN32)

class PosixFd final {
   public:
    explicit PosixFd(int fd = -1) noexcept : m_fd(fd) {}
    ~PosixFd() {
        Close();
    }

    PosixFd(const PosixFd&) = delete;
    PosixFd& operator=(const PosixFd&) = delete;

    [[nodiscard]] int Get() const noexcept {
        return m_fd;
    }

    int CloseWithCheck() noexcept {
        if (m_fd < 0) {
            return 0;
        }
        const int fd = m_fd;
        m_fd = -1;
        return ::close(fd);
    }

    void Close() noexcept {
        (void)CloseWithCheck();
    }

   private:
    int m_fd = -1;
};

FileIdentity IdentityFromPosixStat(const struct stat& st, const fs::path& pathForName) {
    FileIdentity id;
    id.volumeId = static_cast<std::uint64_t>(st.st_dev);
    id.fileId = static_cast<std::uint64_t>(st.st_ino);
    id.size = st.st_size >= 0 ? static_cast<std::uint64_t>(st.st_size) : 0ULL;
#if defined(__APPLE__)
    id.mtimeNs = static_cast<std::int64_t>(st.st_mtimespec.tv_sec) * 1'000'000'000LL +
                 static_cast<std::int64_t>(st.st_mtimespec.tv_nsec);
    id.ctimeNs = static_cast<std::int64_t>(st.st_ctimespec.tv_sec) * 1'000'000'000LL +
                 static_cast<std::int64_t>(st.st_ctimespec.tv_nsec);
#else
    id.mtimeNs =
        static_cast<std::int64_t>(st.st_mtim.tv_sec) * 1'000'000'000LL + static_cast<std::int64_t>(st.st_mtim.tv_nsec);
    id.ctimeNs =
        static_cast<std::int64_t>(st.st_ctim.tv_sec) * 1'000'000'000LL + static_cast<std::int64_t>(st.st_ctim.tv_nsec);
#endif
    id.hardLinkCount = static_cast<std::uint64_t>(st.st_nlink);
    id.posixMode = static_cast<std::uint32_t>(st.st_mode);
    id.isRegularFile = S_ISREG(st.st_mode);
    id.isDirectory = S_ISDIR(st.st_mode);
    id.isSymlink = S_ISLNK(st.st_mode);
    id.isSpecial = !id.isRegularFile && !id.isDirectory && !id.isSymlink;

    const std::string leaf = pathForName.filename().string();
    id.isHidden = !leaf.empty() && leaf != "." && leaf != ".." && leaf.front() == '.';
    id.isReadOnly = (st.st_mode & (S_IWUSR | S_IWGRP | S_IWOTH)) == 0;
#if defined(__APPLE__)
    if ((st.st_flags & UF_HIDDEN) != 0) {
        id.isHidden = true;
    }
    if ((st.st_flags & (UF_IMMUTABLE | SF_IMMUTABLE)) != 0) {
        id.isReadOnly = true;
    }
#endif
    id.valid = true;
    return id;
}

struct timespec TimespecFromNs(std::int64_t totalNs) noexcept {
    struct timespec ts{};
    ts.tv_sec = static_cast<time_t>(totalNs / 1'000'000'000LL);
    std::int64_t rem = totalNs % 1'000'000'000LL;
    if (rem < 0) {
        rem += 1'000'000'000LL;
        ts.tv_sec -= 1;
    }
    ts.tv_nsec = static_cast<long>(rem);
    return ts;
}

std::chrono::system_clock::time_point SysTimeFromTimespec(const struct timespec& ts) noexcept {
    const auto duration =
        std::chrono::duration_cast<std::chrono::system_clock::duration>(std::chrono::seconds(ts.tv_sec)) +
        std::chrono::duration_cast<std::chrono::system_clock::duration>(std::chrono::nanoseconds(ts.tv_nsec));
    return std::chrono::system_clock::time_point(duration);
}

std::error_code FlushPosixFd(int fd) noexcept {
    while (::fsync(fd) != 0) {
        if (errno == EINTR) {
            continue;
        }
        if (errno == EINVAL || errno == ENOTSUP || errno == EROFS) {
            return {};
        }
        return std::error_code(errno, std::generic_category());
    }
    return {};
}

#else  // defined(_WIN32)

class WinThreadErrorModeGuard final {
   public:
    WinThreadErrorModeGuard() noexcept {
        m_active = SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &m_previous) != FALSE;
    }

    ~WinThreadErrorModeGuard() {
        if (m_active) {
            (void)SetThreadErrorMode(m_previous, nullptr);
        }
    }

    WinThreadErrorModeGuard(const WinThreadErrorModeGuard&) = delete;
    WinThreadErrorModeGuard& operator=(const WinThreadErrorModeGuard&) = delete;

   private:
    DWORD m_previous = 0;
    bool m_active = false;
};

class WinHandle final {
   public:
    explicit WinHandle(HANDLE handle = INVALID_HANDLE_VALUE) noexcept : m_handle(handle) {}
    ~WinHandle() {
        Close();
    }

    WinHandle(const WinHandle&) = delete;
    WinHandle& operator=(const WinHandle&) = delete;

    [[nodiscard]] HANDLE Get() const noexcept {
        return m_handle;
    }

    [[nodiscard]] bool Valid() const noexcept {
        return m_handle != INVALID_HANDLE_VALUE && m_handle != nullptr;
    }

    void Close() noexcept {
        if (Valid()) {
            CloseHandle(m_handle);
            m_handle = INVALID_HANDLE_VALUE;
        }
    }

   private:
    HANDLE m_handle = INVALID_HANDLE_VALUE;
};

class WinFindHandle final {
   public:
    explicit WinFindHandle(HANDLE handle = INVALID_HANDLE_VALUE) noexcept : m_handle(handle) {}
    ~WinFindHandle() {
        Close();
    }

    WinFindHandle(const WinFindHandle&) = delete;
    WinFindHandle& operator=(const WinFindHandle&) = delete;

    [[nodiscard]] HANDLE Get() const noexcept {
        return m_handle;
    }

    [[nodiscard]] bool Valid() const noexcept {
        return m_handle != INVALID_HANDLE_VALUE && m_handle != nullptr;
    }

    void Close() noexcept {
        if (Valid()) {
            FindClose(m_handle);
            m_handle = INVALID_HANDLE_VALUE;
        }
    }

   private:
    HANDLE m_handle = INVALID_HANDLE_VALUE;
};

std::chrono::system_clock::time_point SysTimeFromFileTime(const FILETIME& ft) noexcept {
    constexpr std::int64_t kWinToUnixEpoch100Ns = 116'444'736'000'000'000LL;
    ULARGE_INTEGER uli{};
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    using Win100Ns = std::chrono::duration<std::int64_t, std::ratio<1, 10'000'000> >;
    const Win100Ns unixTicks(static_cast<std::int64_t>(uli.QuadPart) - kWinToUnixEpoch100Ns);
    return std::chrono::system_clock::time_point(
        std::chrono::duration_cast<std::chrono::system_clock::duration>(unixTicks));
}

std::int64_t FileTimeToNs(const FILETIME& ft) noexcept {
    ULARGE_INTEGER uli{};
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    return static_cast<std::int64_t>(uli.QuadPart) * 100LL;
}

FILETIME NsToFileTime(std::int64_t ns) noexcept {
    ULARGE_INTEGER uli{};
    uli.QuadPart = ns > 0 ? static_cast<ULONGLONG>(ns / 100LL) : 0ULL;
    FILETIME ft{};
    ft.dwLowDateTime = uli.LowPart;
    ft.dwHighDateTime = uli.HighPart;
    return ft;
}

FileIdentity IdentityFromWinHandleInfo(const BY_HANDLE_FILE_INFORMATION& info, const fs::path& pathForName) {
    FileIdentity id;
    id.volumeId = static_cast<std::uint64_t>(info.dwVolumeSerialNumber);
    id.fileId =
        (static_cast<std::uint64_t>(info.nFileIndexHigh) << 32U) | static_cast<std::uint64_t>(info.nFileIndexLow);
    id.size = (static_cast<std::uint64_t>(info.nFileSizeHigh) << 32U) | static_cast<std::uint64_t>(info.nFileSizeLow);
    id.mtimeNs = FileTimeToNs(info.ftLastWriteTime);
    id.ctimeNs = FileTimeToNs(info.ftCreationTime);
    id.hardLinkCount = static_cast<std::uint64_t>(info.nNumberOfLinks);
    id.winAttributes = static_cast<std::uint32_t>(info.dwFileAttributes);

    const bool isReparse = (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
    const bool isDirAttr = (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    const bool isDevice = (info.dwFileAttributes & FILE_ATTRIBUTE_DEVICE) != 0;

    id.isSymlink = isReparse;
    id.isDirectory = isDirAttr && !isReparse;
    id.isRegularFile = !isDirAttr && !isReparse && !isDevice;
    id.isSpecial = isDevice;

    const std::string leaf = pathForName.filename().string();
    id.isHidden = ((info.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) != 0) ||
                  (!leaf.empty() && leaf != "." && leaf != ".." && leaf.front() == '.');
    id.isReadOnly = (info.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0;
    id.valid = true;
    return id;
}

#endif  // defined(_WIN32)

#if defined(__linux__)

struct LinuxMountEntry {
    std::uint64_t majorNum = 0;
    std::uint64_t minorNum = 0;
    std::string mountPoint;
    std::string fsType;
    std::string mountSource;
    bool readOnly = false;
};

std::string UnescapeOctalMountField(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 3 < raw.size() && raw[i + 1] >= '0' && raw[i + 1] <= '7' && raw[i + 2] >= '0' &&
            raw[i + 2] <= '7' && raw[i + 3] >= '0' && raw[i + 3] <= '7') {
            const int val = ((raw[i + 1] - '0') << 6) | ((raw[i + 2] - '0') << 3) | (raw[i + 3] - '0');
            out.push_back(static_cast<char>(val));
            i += 3;
        } else {
            out.push_back(raw[i]);
        }
    }
    return out;
}

std::vector<LinuxMountEntry> ParseLinuxMountInfo() {
    std::vector<LinuxMountEntry> entries;
    std::ifstream file("/proc/self/mountinfo");
    if (!file) {
        return entries;
    }

    std::string line;
    while (std::getline(file, line)) {
        const std::size_t separator = line.find(" - ");
        if (separator == std::string::npos) {
            continue;
        }

        std::istringstream left(line.substr(0, separator));
        std::istringstream right(line.substr(separator + 3));

        int mountId = 0;
        int parentId = 0;
        std::string majorMinor;
        std::string root;
        std::string mountPoint;
        std::string mountOpts;
        if (!(left >> mountId >> parentId >> majorMinor >> root >> mountPoint >> mountOpts)) {
            continue;
        }

        std::string fsType;
        std::string mountSource;
        if (!(right >> fsType >> mountSource)) {
            continue;
        }

        LinuxMountEntry entry;
        const std::size_t colon = majorMinor.find(':');
        if (colon != std::string::npos) {
            try {
                entry.majorNum = std::stoull(majorMinor.substr(0, colon));
                entry.minorNum = std::stoull(majorMinor.substr(colon + 1));
            } catch (...) {
                entry.majorNum = 0;
                entry.minorNum = 0;
            }
        }
        entry.mountPoint = UnescapeOctalMountField(mountPoint);
        entry.fsType = UnescapeOctalMountField(fsType);
        entry.mountSource = UnescapeOctalMountField(mountSource);
        entry.readOnly = (mountOpts == "ro" || mountOpts.starts_with("ro,") ||
                          mountOpts.find(",ro,") != std::string::npos || mountOpts.ends_with(",ro"));
        entries.push_back(std::move(entry));
    }
    return entries;
}

bool ReadSysfsBoolFlag(const fs::path& flagFile) {
    std::ifstream file(flagFile);
    char value = '0';
    if (file >> value) {
        return value == '1';
    }
    return false;
}

bool IsLinuxBlockDeviceRemovable(std::uint64_t majorNum, std::uint64_t minorNum, const std::string& mountPoint) {
    if (mountPoint.starts_with("/media/") || mountPoint.starts_with("/run/media/")) {
        return true;
    }
    if (majorNum == 0) {
        return false;
    }
    const fs::path sysBlock = fs::path("/sys/dev/block") / (std::to_string(majorNum) + ":" + std::to_string(minorNum));
    if (ReadSysfsBoolFlag(sysBlock / "removable") || ReadSysfsBoolFlag(sysBlock / ".." / "removable")) {
        return true;
    }
    return false;
}

bool IsPseudoLinuxFilesystem(const std::string& fsType, const std::string& mountPoint) {
    static const std::unordered_set<std::string> kPseudoTypes = {
        "proc",     "sysfs",       "devtmpfs",  "devpts",  "cgroup",  "cgroup2",    "pstore",   "bpf",
        "autofs",   "mqueue",      "hugetlbfs", "debugfs", "tracefs", "securityfs", "configfs", "fusectl",
        "efivarfs", "binfmt_misc", "nsfs",      "sockfs",  "pipefs",  "rpc_pipefs"};
    if (kPseudoTypes.contains(fsType)) {
        return true;
    }
    if (mountPoint.starts_with("/proc") || mountPoint.starts_with("/sys") || mountPoint.starts_with("/dev") ||
        mountPoint.starts_with("/run/lock") || mountPoint.starts_with("/run/user") ||
        mountPoint.starts_with("/snap/")) {
        return true;
    }
    return false;
}

FilesystemKind ClassifyLinuxStatfsMagic(unsigned long magic, const std::string& mountFsType) {
    const FilesystemKind byName = ClassifyFilesystemName(mountFsType);
    if (byName != FilesystemKind::Unknown && byName != FilesystemKind::Other) {
        return byName;
    }
    switch (magic) {
        case 0xEF53UL:
            return FilesystemKind::Ext;
        case 0x58465342UL:
            return FilesystemKind::Xfs;
        case 0x9123683EUL:
            return FilesystemKind::Btrfs;
        case 0x2FC12FC1UL:
            return FilesystemKind::Zfs;
        case 0x4D44UL:
            return FilesystemKind::Fat;
        case 0x2011BAB0UL:
            return FilesystemKind::ExFat;
        case 0x5346544EUL:
        case 0x7366746EUL:
            return FilesystemKind::Ntfs;
        case 0x517BUL:
        case 0xFF534D42UL:
        case 0xFE534D42UL:
            return FilesystemKind::NetworkSmb;
        case 0x6969UL:
            return FilesystemKind::NetworkNfs;
        case 0x65735546UL:
            return FilesystemKind::Fuse;
        case 0x01021994UL:
            return FilesystemKind::Tmpfs;
        default:
            return byName;
    }
}

#endif  // defined(__linux__)

}  // namespace

FileErrorKind ClassifyError(const std::error_code& ec) noexcept {
    if (!ec) {
        return FileErrorKind::None;
    }

#if defined(_WIN32)
    if (ec.category() == std::system_category()) {
        switch (static_cast<DWORD>(ec.value())) {
            case ERROR_FILE_NOT_FOUND:
            case ERROR_PATH_NOT_FOUND:
            case ERROR_INVALID_DRIVE:
                return FileErrorKind::NotFound;
            case ERROR_FILE_EXISTS:
            case ERROR_ALREADY_EXISTS:
                return FileErrorKind::AlreadyExists;
            case ERROR_ACCESS_DENIED:
            case ERROR_SHARING_VIOLATION:
            case ERROR_LOCK_VIOLATION:
                return FileErrorKind::PermissionDenied;
            case ERROR_PRIVILEGE_NOT_HELD:
            case ERROR_INVALID_FUNCTION:
            case ERROR_NOT_SUPPORTED:
                return FileErrorKind::SymlinkUnsupported;
            case ERROR_WRITE_PROTECT:
                return FileErrorKind::ReadOnlyFilesystem;
            case ERROR_NOT_SAME_DEVICE:
                return FileErrorKind::CrossVolumeNotAllowed;
            case ERROR_DISK_FULL:
            case ERROR_HANDLE_DISK_FULL:
                return FileErrorKind::InsufficientSpace;
            case ERROR_FILE_TOO_LARGE:
                return FileErrorKind::FileTooLargeForFilesystem;
            case ERROR_INVALID_NAME:
            case ERROR_FILENAME_EXCED_RANGE:
            case ERROR_BAD_PATHNAME:
                return FileErrorKind::InvalidNameForFilesystem;
            case ERROR_DIR_NOT_EMPTY:
                return FileErrorKind::DirectoryNotEmpty;
            case ERROR_DIRECTORY:
                return FileErrorKind::NotADirectory;
            case ERROR_DEVICE_NOT_CONNECTED:
            case ERROR_NOT_READY:
            case ERROR_NO_MEDIA_IN_DRIVE:
            case ERROR_MEDIA_CHANGED:
            case ERROR_DEV_NOT_EXIST:
            case ERROR_GEN_FAILURE:
            case ERROR_CRC:
            case ERROR_SECTOR_NOT_FOUND:
                return FileErrorKind::DeviceDisconnected;
            case ERROR_BAD_NETPATH:
            case ERROR_BAD_NET_NAME:
            case ERROR_UNEXP_NET_ERR:
            case ERROR_NETNAME_DELETED:
            case ERROR_NETWORK_UNREACHABLE:
            case ERROR_REM_NOT_LIST:
                return FileErrorKind::NetworkUnavailable;
            case ERROR_REQUEST_ABORTED:
            case ERROR_OPERATION_ABORTED:
            case ERROR_CANCELLED:
                return FileErrorKind::Cancelled;
            default:
                break;
        }
    }
#endif

    if (ec == std::errc::operation_canceled) {
        return FileErrorKind::Cancelled;
    }
    if (ec == std::errc::no_such_file_or_directory) {
        return FileErrorKind::NotFound;
    }
    if (ec == std::errc::file_exists) {
        return FileErrorKind::AlreadyExists;
    }
    if (ec == std::errc::not_a_directory) {
        return FileErrorKind::NotADirectory;
    }
    if (ec == std::errc::is_a_directory) {
        return FileErrorKind::IsADirectory;
    }
    if (ec == std::errc::directory_not_empty) {
        return FileErrorKind::DirectoryNotEmpty;
    }
    if (ec == std::errc::permission_denied || ec == std::errc::operation_not_permitted) {
        return FileErrorKind::PermissionDenied;
    }
    if (ec == std::errc::read_only_file_system) {
        return FileErrorKind::ReadOnlyFilesystem;
    }
    if (ec == std::errc::cross_device_link) {
        return FileErrorKind::CrossVolumeNotAllowed;
    }
    if (ec == std::errc::no_space_on_device) {
        return FileErrorKind::InsufficientSpace;
    }
    if (ec == std::errc::file_too_large) {
        return FileErrorKind::FileTooLargeForFilesystem;
    }
    if (ec == std::errc::filename_too_long) {
        return FileErrorKind::InvalidNameForFilesystem;
    }
    if (ec == std::errc::too_many_symbolic_link_levels) {
        return FileErrorKind::SymlinkCycle;
    }
    if (ec == std::errc::no_such_device_or_address || ec == std::errc::no_such_device) {
        return FileErrorKind::DeviceDisconnected;
    }
    if (ec == std::errc::not_connected || ec == std::errc::timed_out || ec == std::errc::network_down ||
        ec == std::errc::network_unreachable || ec == std::errc::host_unreachable ||
        ec == std::errc::connection_reset || ec == std::errc::connection_aborted) {
        return FileErrorKind::NetworkUnavailable;
    }
    if (ec == std::errc::operation_not_supported || ec == std::errc::function_not_supported) {
        return FileErrorKind::SymlinkUnsupported;
    }
    if (ec == std::errc::invalid_argument) {
        return FileErrorKind::InvalidArgument;
    }
    if (ec == std::errc::io_error) {
        return FileErrorKind::IoError;
    }

#if !defined(_WIN32) && (defined(EDQUOT) || defined(ESTALE) || defined(EHOSTDOWN))
    const int code = ec.value();
#if defined(EDQUOT)
    if (code == EDQUOT) {
        return FileErrorKind::InsufficientSpace;
    }
#endif
#if defined(ESTALE)
    if (code == ESTALE) {
        return FileErrorKind::DeviceDisconnected;
    }
#endif
#if defined(EHOSTDOWN)
    if (code == EHOSTDOWN) {
        return FileErrorKind::NetworkUnavailable;
    }
#endif
#endif

    return FileErrorKind::Unknown;
}

bool IsDisconnectOrMediaError(FileErrorKind kind) noexcept {
    return kind == FileErrorKind::DeviceDisconnected || kind == FileErrorKind::NetworkUnavailable ||
           kind == FileErrorKind::MountPointChanged;
}

FileIdentity InspectPath(const fs::path& path, bool followSymlinks, std::error_code& ec) {
    ec.clear();
    if (path.empty()) {
        ec = std::make_error_code(std::errc::invalid_argument);
        return {};
    }

#if defined(_WIN32)
    const WinThreadErrorModeGuard errorModeGuard;
    DWORD flags = FILE_FLAG_BACKUP_SEMANTICS;
    if (!followSymlinks) {
        flags |= FILE_FLAG_OPEN_REPARSE_POINT;
    }
    WinHandle handle(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, flags,
                                 nullptr));
    if (!handle.Valid()) {
        // Fallback to GetFileAttributesExW for locked system files such as pagefile.sys.
        WIN32_FILE_ATTRIBUTE_DATA attrData{};
        if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attrData) == FALSE) {
            ec = std::error_code(static_cast<int>(GetLastError()), std::system_category());
            return {};
        }
        BY_HANDLE_FILE_INFORMATION synthetic{};
        synthetic.dwFileAttributes = attrData.dwFileAttributes;
        synthetic.ftCreationTime = attrData.ftCreationTime;
        synthetic.ftLastAccessTime = attrData.ftLastAccessTime;
        synthetic.ftLastWriteTime = attrData.ftLastWriteTime;
        synthetic.nFileSizeHigh = attrData.nFileSizeHigh;
        synthetic.nFileSizeLow = attrData.nFileSizeLow;
        synthetic.nNumberOfLinks = 1;
        return IdentityFromWinHandleInfo(synthetic, path);
    }

    BY_HANDLE_FILE_INFORMATION info{};
    if (GetFileInformationByHandle(handle.Get(), &info) == FALSE) {
        ec = std::error_code(static_cast<int>(GetLastError()), std::system_category());
        return {};
    }
    return IdentityFromWinHandleInfo(info, path);
#else
    struct stat st{};
    const int rc = followSymlinks ? ::stat(path.c_str(), &st) : ::lstat(path.c_str(), &st);
    if (rc != 0) {
        ec = std::error_code(errno, std::generic_category());
        return {};
    }
    return IdentityFromPosixStat(st, path);
#endif
}

void EnumerateDirectory(const fs::path& directory, const DirectoryEnumerateFilter& filter,
                        const CancelCheckHandler& handleIsCancelled, const DirectoryEntryHandler& handleEntry,
                        std::error_code& ec) {
    ec.clear();
    if (!handleEntry) {
        return;
    }

    const bool hasExtensionFilter = filter.allowedExtensions != nullptr && !filter.allowedExtensions->empty();

#if defined(_WIN32)
    const WinThreadErrorModeGuard errorModeGuard;
    const std::wstring pattern = (directory / L"*").wstring();
    WIN32_FIND_DATAW findData{};
    WinFindHandle findHandle(FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &findData, FindExSearchNameMatch,
                                              nullptr, FIND_FIRST_EX_LARGE_FETCH));
    if (!findHandle.Valid()) {
        const DWORD err = GetLastError();
        if (err != ERROR_FILE_NOT_FOUND && err != ERROR_NO_MORE_FILES) {
            ec = std::error_code(static_cast<int>(err), std::system_category());
        }
        return;
    }

    do {
        if (handleIsCancelled && handleIsCancelled()) {
            return;
        }
        if (std::wcscmp(findData.cFileName, L".") == 0 || std::wcscmp(findData.cFileName, L"..") == 0) {
            continue;
        }

        const DWORD attrs = findData.dwFileAttributes;
        const bool isSymlink = (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
        if (isSymlink && !filter.includeSymlinks) {
            continue;
        }

        const bool isDirAttr = (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
        const bool isDevice = (attrs & FILE_ATTRIBUTE_DEVICE) != 0;
        const bool isDirectory = isDirAttr && !isSymlink;
        const bool isRegularFile = !isDirAttr && !isSymlink && !isDevice;
        const bool isDotHidden = findData.cFileName[0] == L'.';
        const bool isHidden = ((attrs & FILE_ATTRIBUTE_HIDDEN) != 0) || isDotHidden;
        if (isHidden && !filter.showHidden) {
            continue;
        }

        fs::path entryPath = directory / findData.cFileName;
        if (hasExtensionFilter && !isDirectory && !isSymlink) {
            const std::string ext = ToLowerAscii(entryPath.extension().string());
            if (!filter.allowedExtensions->contains(ext)) {
                continue;
            }
        }

        DirectoryEntryInfo entry;
        entry.name = entryPath.filename().string();
        entry.path = std::move(entryPath);
        entry.isSymlink = isSymlink;
        entry.isDirectory = isDirectory;
        entry.isRegularFile = isRegularFile;
        entry.isSpecial = isDevice;
        entry.isHidden = isHidden;
        entry.isReadOnly = (attrs & FILE_ATTRIBUTE_READONLY) != 0;
        if (isRegularFile) {
            entry.size = (static_cast<std::uint64_t>(findData.nFileSizeHigh) << 32U) |
                         static_cast<std::uint64_t>(findData.nFileSizeLow);
        }
        if (findData.ftLastWriteTime.dwLowDateTime != 0 || findData.ftLastWriteTime.dwHighDateTime != 0) {
            entry.modifiedSysTime = SysTimeFromFileTime(findData.ftLastWriteTime);
        }

        if (!handleEntry(std::move(entry))) {
            return;
        }
    } while (FindNextFileW(findHandle.Get(), &findData) != FALSE);

    const DWORD err = GetLastError();
    if (err != ERROR_NO_MORE_FILES) {
        ec = std::error_code(static_cast<int>(err), std::system_category());
    }
#else
    for (fs::directory_iterator it(directory, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::directory_iterator{}; it.increment(ec)) {
        if (handleIsCancelled && handleIsCancelled()) {
            return;
        }

        const fs::path entryPath = it->path();
        std::string name = entryPath.filename().string();
        if (!filter.showHidden && !name.empty() && name.front() == '.') {
            continue;
        }
        if (!filter.includeSymlinks) {
            std::error_code symEc;
            if (it->is_symlink(symEc) && !symEc) {
                continue;
            }
        }
        if (hasExtensionFilter) {
            std::error_code symEc;
            const bool isSym = it->is_symlink(symEc);
            if (!symEc && !isSym) {
                std::error_code dirEc;
                const bool isDir = it->is_directory(dirEc);
                if (!dirEc && !isDir) {
                    const std::string ext = ToLowerAscii(entryPath.extension().string());
                    if (!filter.allowedExtensions->contains(ext)) {
                        continue;
                    }
                }
            }
        }

        struct stat st{};
        if (::lstat(entryPath.c_str(), &st) != 0) {
            continue;
        }
        const FileIdentity linkId = IdentityFromPosixStat(st, entryPath);
        if (linkId.isSymlink && !filter.includeSymlinks) {
            continue;
        }
        if (linkId.isHidden && !filter.showHidden) {
            continue;
        }

        DirectoryEntryInfo entry;
        entry.path = entryPath;
        entry.name = std::move(name);
        entry.isSymlink = linkId.isSymlink;
        entry.isHidden = linkId.isHidden;
        entry.isReadOnly = linkId.isReadOnly;
        entry.isSpecial = linkId.isSpecial;
        entry.isDirectory = linkId.isDirectory;
        entry.isRegularFile = linkId.isRegularFile;
        entry.size = linkId.isRegularFile ? linkId.size : 0ULL;
#if defined(__APPLE__)
        entry.modifiedSysTime = SysTimeFromTimespec(st.st_mtimespec);
#else
        entry.modifiedSysTime = SysTimeFromTimespec(st.st_mtim);
#endif

        if (!handleEntry(std::move(entry))) {
            return;
        }
    }
#endif
}

VolumeInfo QueryVolumeInfo(const fs::path& path, std::error_code& ec) {
    ec.clear();
    VolumeInfo info;
    const fs::path probe = FindExistingAncestor(path);

#if defined(_WIN32)
    const WinThreadErrorModeGuard errorModeGuard;
    std::wstring volumeRoot(MAX_PATH + 1, L'\0');
    if (GetVolumePathNameW(probe.c_str(), volumeRoot.data(), static_cast<DWORD>(volumeRoot.size())) == FALSE) {
        ec = std::error_code(static_cast<int>(GetLastError()), std::system_category());
        return info;
    }
    volumeRoot.resize(std::wcslen(volumeRoot.c_str()));
    info.mountPoint = fs::path(volumeRoot);
    info.deviceName = info.mountPoint.string();

    const UINT driveType = GetDriveTypeW(volumeRoot.c_str());
    info.capabilities.removable = (driveType == DRIVE_REMOVABLE || driveType == DRIVE_CDROM);
    info.capabilities.ejectable = info.capabilities.removable;
    info.capabilities.network = (driveType == DRIVE_REMOTE);

    std::array<wchar_t, MAX_PATH + 1> volumeName{};
    std::array<wchar_t, MAX_PATH + 1> fsName{};
    DWORD serialNumber = 0;
    DWORD maxComponentLen = 255;
    DWORD fsFlags = 0;
    if (GetVolumeInformationW(volumeRoot.c_str(), volumeName.data(), static_cast<DWORD>(volumeName.size()),
                              &serialNumber, &maxComponentLen, &fsFlags, fsName.data(),
                              static_cast<DWORD>(fsName.size())) != FALSE) {
        info.volumeId = static_cast<std::uint64_t>(serialNumber);
        info.label = fs::path(volumeName.data()).string();
        info.filesystemName = fs::path(fsName.data()).string();
        info.filesystemKind = ClassifyFilesystemName(info.filesystemName);
        ApplyFilesystemDefaults(info.filesystemKind, info.capabilities);

        info.capabilities.maxComponentLength = static_cast<std::size_t>(maxComponentLen);
        info.capabilities.caseSensitive = (fsFlags & FILE_CASE_SENSITIVE_SEARCH) != 0;
        info.capabilities.casePreserving = (fsFlags & FILE_CASE_PRESERVED_NAMES) != 0;
        info.capabilities.readOnly = (fsFlags & FILE_READ_ONLY_VOLUME) != 0 || (driveType == DRIVE_CDROM);
        info.capabilities.supportsSymlinks = (fsFlags & FILE_SUPPORTS_REPARSE_POINTS) != 0;
        info.capabilities.supportsHardLinks = (fsFlags & FILE_SUPPORTS_HARD_LINKS) != 0;
#ifdef FILE_SUPPORTS_BLOCK_REFCOUNTING
        if ((fsFlags & FILE_SUPPORTS_BLOCK_REFCOUNTING) != 0) {
            info.capabilities.supportsCopyOnWrite = true;
        }
#endif
    } else {
        ec = std::error_code(static_cast<int>(GetLastError()), std::system_category());
        return info;
    }

    ULARGE_INTEGER freeAvailable{};
    ULARGE_INTEGER totalBytes{};
    ULARGE_INTEGER totalFree{};
    if (GetDiskFreeSpaceExW(probe.c_str(), &freeAvailable, &totalBytes, &totalFree) != FALSE) {
        info.availableBytes = static_cast<std::uintmax_t>(freeAvailable.QuadPart);
        info.totalBytes = static_cast<std::uintmax_t>(totalBytes.QuadPart);
    }

    DWORD sectorsPerCluster = 0;
    DWORD bytesPerSector = 0;
    DWORD freeClusters = 0;
    DWORD totalClusters = 0;
    if (GetDiskFreeSpaceW(volumeRoot.c_str(), &sectorsPerCluster, &bytesPerSector, &freeClusters, &totalClusters) !=
        FALSE) {
        const std::uintmax_t clusterBytes =
            static_cast<std::uintmax_t>(sectorsPerCluster) * static_cast<std::uintmax_t>(bytesPerSector);
        if (clusterBytes > 0) {
            info.blockSize = clusterBytes;
        }
    }
    return info;

#elif defined(__APPLE__)
    struct stat st{};
    if (::stat(probe.c_str(), &st) != 0) {
        ec = std::error_code(errno, std::generic_category());
        return info;
    }
    info.volumeId = static_cast<std::uint64_t>(st.st_dev);

    struct statfs sfs{};
    if (::statfs(probe.c_str(), &sfs) != 0) {
        ec = std::error_code(errno, std::generic_category());
        return info;
    }

    info.mountPoint = fs::path(sfs.f_mntonname);
    info.deviceName = sfs.f_mntfromname;
    info.filesystemName = sfs.f_fstypename;
    info.label = info.mountPoint == "/" ? std::string("Macintosh HD") : info.mountPoint.filename().string();
    info.filesystemKind = ClassifyFilesystemName(info.filesystemName);
    ApplyFilesystemDefaults(info.filesystemKind, info.capabilities);

    const std::uintmax_t bsize = sfs.f_bsize > 0 ? static_cast<std::uintmax_t>(sfs.f_bsize) : 4096ULL;
    info.blockSize = bsize;
    info.totalBytes = static_cast<std::uintmax_t>(sfs.f_blocks) * bsize;
    info.availableBytes = static_cast<std::uintmax_t>(sfs.f_bavail) * bsize;

    info.capabilities.readOnly = (sfs.f_flags & MNT_RDONLY) != 0;
    if ((sfs.f_flags & MNT_LOCAL) == 0) {
        info.capabilities.network = true;
    }
    const std::string mountStr = info.mountPoint.string();
    const bool externalMount = mountStr.starts_with("/Volumes/") && !mountStr.starts_with("/System/Volumes/");
    info.capabilities.removable = ((sfs.f_flags & MNT_REMOVABLE) != 0);
    info.capabilities.ejectable = info.capabilities.removable || externalMount;

    errno = 0;
    const long caseSensitive = ::pathconf(probe.c_str(), _PC_CASE_SENSITIVE);
    if (caseSensitive >= 0) {
        info.capabilities.caseSensitive = (caseSensitive != 0);
    }
    errno = 0;
    const long nameMax = ::pathconf(probe.c_str(), _PC_NAME_MAX);
    if (nameMax > 0) {
        info.capabilities.maxComponentLength = static_cast<std::size_t>(nameMax);
    }
    errno = 0;
    const long fileSizeBits = ::pathconf(probe.c_str(), _PC_FILESIZEBITS);
    if (fileSizeBits > 0 && fileSizeBits <= 32) {
        info.capabilities.maxFileSize = std::min(info.capabilities.maxFileSize, kFat32MaxFileSize);
    }
    return info;

#elif defined(__linux__)
    struct stat st{};
    if (::stat(probe.c_str(), &st) != 0) {
        ec = std::error_code(errno, std::generic_category());
        return info;
    }
    info.volumeId = static_cast<std::uint64_t>(st.st_dev);

    struct statvfs svfs{};
    if (::statvfs(probe.c_str(), &svfs) != 0) {
        ec = std::error_code(errno, std::generic_category());
        return info;
    }

    struct statfs sfs{};
    const bool haveStatfs = (::statfs(probe.c_str(), &sfs) == 0);

    const std::uintmax_t frsize = svfs.f_frsize > 0
                                      ? static_cast<std::uintmax_t>(svfs.f_frsize)
                                      : (svfs.f_bsize > 0 ? static_cast<std::uintmax_t>(svfs.f_bsize) : 4096ULL);
    info.blockSize = frsize;
    info.totalBytes = static_cast<std::uintmax_t>(svfs.f_blocks) * frsize;
    info.availableBytes = static_cast<std::uintmax_t>(svfs.f_bavail) * frsize;
    info.capabilities.readOnly = (svfs.f_flag & ST_RDONLY) != 0;
    if (svfs.f_namemax > 0) {
        info.capabilities.maxComponentLength = static_cast<std::size_t>(svfs.f_namemax);
    }

    const std::uint64_t devMajor = static_cast<std::uint64_t>(major(st.st_dev));
    const std::uint64_t devMinor = static_cast<std::uint64_t>(minor(st.st_dev));
    std::string matchedMountPoint;
    std::string matchedFsType;
    std::string matchedSource;

    const std::string canonicalProbe = fs::weakly_canonical(probe, ec).string();
    ec.clear();
    for (const auto& entry : ParseLinuxMountInfo()) {
        if (entry.majorNum == devMajor && entry.minorNum == devMinor) {
            if (entry.mountPoint.size() >= matchedMountPoint.size()) {
                matchedMountPoint = entry.mountPoint;
                matchedFsType = entry.fsType;
                matchedSource = entry.mountSource;
                if (entry.readOnly) {
                    info.capabilities.readOnly = true;
                }
            }
        } else if (!canonicalProbe.empty() && canonicalProbe.starts_with(entry.mountPoint) &&
                   entry.mountPoint.size() > matchedMountPoint.size()) {
            matchedMountPoint = entry.mountPoint;
            matchedFsType = entry.fsType;
            matchedSource = entry.mountSource;
        }
    }

    info.mountPoint = matchedMountPoint.empty() ? fs::path("/") : fs::path(matchedMountPoint);
    info.deviceName = matchedSource;
    info.filesystemName = matchedFsType;
    info.label = info.mountPoint == "/" ? std::string("Root") : info.mountPoint.filename().string();
    info.filesystemKind =
        ClassifyLinuxStatfsMagic(haveStatfs ? static_cast<unsigned long>(sfs.f_type) : 0UL, matchedFsType);
    ApplyFilesystemDefaults(info.filesystemKind, info.capabilities);

    const bool removable = IsLinuxBlockDeviceRemovable(devMajor, devMinor, info.mountPoint.string());
    info.capabilities.removable = removable;
    info.capabilities.ejectable = removable;
    return info;

#else
    info.mountPoint = probe.root_path();
    const fs::space_info sp = fs::space(probe, ec);
    if (!ec) {
        info.totalBytes = sp.capacity;
        info.availableBytes = sp.available;
    }
    return info;
#endif
}

std::vector<VolumeInfo> ListMountedVolumes(std::error_code& ec) {
    ec.clear();
    std::vector<VolumeInfo> volumes;

#if defined(_WIN32)
    const WinThreadErrorModeGuard errorModeGuard;
    const DWORD needed = GetLogicalDriveStringsW(0, nullptr);
    if (needed == 0) {
        ec = std::error_code(static_cast<int>(GetLastError()), std::system_category());
        return volumes;
    }

    std::vector<wchar_t> buffer(static_cast<std::size_t>(needed) + 1U, L'\0');
    if (GetLogicalDriveStringsW(needed, buffer.data()) == 0) {
        ec = std::error_code(static_cast<int>(GetLastError()), std::system_category());
        return volumes;
    }

    const wchar_t* cursor = buffer.data();
    while (*cursor != L'\0') {
        const fs::path root(cursor);
        std::error_code volEc;
        VolumeInfo info = QueryVolumeInfo(root, volEc);
        if (!volEc) {
            volumes.push_back(std::move(info));
        }
        cursor += std::wcslen(cursor) + 1;
    }
    return volumes;

#elif defined(__APPLE__)
    const int count = ::getfsstat(nullptr, 0, MNT_NOWAIT);
    if (count <= 0) {
        if (count < 0) {
            ec = std::error_code(errno, std::generic_category());
        }
        return volumes;
    }

    std::vector<struct statfs> mounts(static_cast<std::size_t>(count) + 4U);
    const int fetched = ::getfsstat(mounts.data(), static_cast<int>(mounts.size() * sizeof(struct statfs)), MNT_NOWAIT);
    if (fetched < 0) {
        ec = std::error_code(errno, std::generic_category());
        return volumes;
    }

    std::unordered_set<std::string> seenMounts;
    for (int i = 0; i < fetched; ++i) {
        const auto& m = mounts[static_cast<std::size_t>(i)];
        const std::string mountPath = m.f_mntonname;
        const std::string fsType = m.f_fstypename;

        if (fsType == "devfs" || fsType == "autofs") {
            continue;
        }
        if (mountPath != "/" && (m.f_flags & MNT_DONTBROWSE) != 0 && !mountPath.starts_with("/Volumes/")) {
            continue;
        }
        if (mountPath.starts_with("/System/Volumes/")) {
            continue;
        }
        if (!seenMounts.insert(mountPath).second) {
            continue;
        }

        std::error_code volEc;
        VolumeInfo info = QueryVolumeInfo(fs::path(mountPath), volEc);
        if (!volEc) {
            volumes.push_back(std::move(info));
        }
    }
    return volumes;

#elif defined(__linux__)
    std::unordered_set<std::string> seenMounts;
    for (const auto& entry : ParseLinuxMountInfo()) {
        if (IsPseudoLinuxFilesystem(entry.fsType, entry.mountPoint)) {
            continue;
        }
        if (!seenMounts.insert(entry.mountPoint).second) {
            continue;
        }
        std::error_code volEc;
        VolumeInfo info = QueryVolumeInfo(fs::path(entry.mountPoint), volEc);
        if (!volEc) {
            volumes.push_back(std::move(info));
        }
    }
    return volumes;

#else
    VolumeInfo rootInfo = QueryVolumeInfo(fs::path("/"), ec);
    if (!ec) {
        volumes.push_back(std::move(rootInfo));
    }
    return volumes;
#endif
}

bool ValidateLeafNameForVolume(const fs::path& leafName, const VolumeInfo& volume, std::string* diagnostic) {
    const auto& nativeName = leafName.native();
    if (leafName.empty() || leafName == "." || leafName == "..") {
        if (diagnostic != nullptr) {
            *diagnostic = "Filename must not be empty, '.', or '..'.";
        }
        return false;
    }
    if (leafName.has_root_path() || leafName != leafName.filename()) {
        if (diagnostic != nullptr) {
            *diagnostic = "Filename must be a single path component without directory separators.";
        }
        return false;
    }
    if (nativeName.find(fs::path::value_type{}) != fs::path::string_type::npos) {
        if (diagnostic != nullptr) {
            *diagnostic = "Filename contains an embedded NUL character.";
        }
        return false;
    }

    const std::string utf8 = leafName.string();
    if (utf8.find('/') != std::string::npos) {
        if (diagnostic != nullptr) {
            *diagnostic = "Filename contains '/'.";
        }
        return false;
    }

    if (volume.capabilities.maxComponentLength > 0 && utf8.size() > volume.capabilities.maxComponentLength) {
        if (diagnostic != nullptr) {
            *diagnostic = "Filename exceeds destination filesystem maximum component length (" +
                          std::to_string(volume.capabilities.maxComponentLength) + ").";
        }
        return false;
    }

#if !defined(_WIN32)
    if (!RequiresWindowsStyleNameRules(volume.filesystemKind)) {
        return true;
    }
#endif
    static constexpr std::string_view kForbidden = "<>:\"/\\|?*";
    for (unsigned char ch : utf8) {
        if (ch < 0x20U) {
            if (diagnostic != nullptr) {
                *diagnostic = "Filename contains ASCII control characters unsupported by FAT/exFAT/NTFS/SMB.";
            }
            return false;
        }
        if (kForbidden.find(static_cast<char>(ch)) != std::string_view::npos) {
            if (diagnostic != nullptr) {
                *diagnostic = std::string("Filename contains character '") + static_cast<char>(ch) +
                              "' unsupported by target filesystem.";
            }
            return false;
        }
    }
    if (utf8.ends_with('.') || utf8.ends_with(' ')) {
        if (diagnostic != nullptr) {
            *diagnostic = "Target filesystem forbids filenames ending with a space or period.";
        }
        return false;
    }
    if (IsReservedDosBaseName(utf8)) {
        if (diagnostic != nullptr) {
            *diagnostic = "Filename uses a reserved DOS/Windows device name (CON, PRN, AUX, NUL, COM1-9, LPT1-9).";
        }
        return false;
    }
    return true;
}

fs::path SanitizeLeafNameForVolume(const fs::path& leafName, const VolumeInfo& volume) {
    std::string utf8 = leafName.filename().string();
    std::erase(utf8, '\0');

    std::ranges::replace(utf8, '/', '_');

#if !defined(_WIN32)
    const bool applyWinRules = RequiresWindowsStyleNameRules(volume.filesystemKind);
#else
    constexpr bool applyWinRules = true;
#endif
    if (applyWinRules) {
        static constexpr std::string_view kForbidden = "<>:\"/\\|?*";
        std::ranges::replace_if(
            utf8,
            [](char ch) {
                return static_cast<unsigned char>(ch) < 0x20U || kForbidden.find(ch) != std::string_view::npos;
            },
            '_');
        while (!utf8.empty() && (utf8.back() == ' ' || utf8.back() == '.')) {
            utf8.pop_back();
        }
        if (IsReservedDosBaseName(utf8)) {
            utf8.insert(0, "_");
        }
    }

    if (utf8.empty() || utf8 == "." || utf8 == "..") {
        utf8 = "_unnamed";
    }

    const std::size_t maxLen =
        volume.capabilities.maxComponentLength > 0 ? volume.capabilities.maxComponentLength : 255U;
    if (utf8.size() > maxLen) {
        // Truncate cleanly on a UTF-8 codepoint lead boundary while keeping the extension when practical.
        std::size_t cut = maxLen;
        while (cut > 0 && (static_cast<unsigned char>(utf8[cut]) & 0xC0U) == 0x80U) {
            --cut;
        }
        utf8.resize(cut > 0 ? cut : maxLen);
    }
    return fs::path(utf8);
}

fs::path MakeStagingPath(const fs::path& parentDirectory, const std::string& prefix) {
    static std::atomic<std::uint64_t> sequence{0};
    const auto stamp = static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::uint64_t seq = sequence.fetch_add(1, std::memory_order_relaxed);
#if defined(_WIN32)
    const auto pid = static_cast<std::uint64_t>(GetCurrentProcessId());
#else
    const auto pid = static_cast<std::uint64_t>(::getpid());
#endif
    return parentDirectory / (".rottools-" + prefix + "-" + std::to_string(pid) + "-" + std::to_string(stamp) + "-" +
                              std::to_string(seq) + ".part");
}

std::error_code AtomicRenameNoReplace(const fs::path& source, const fs::path& destination) {
#if defined(_WIN32)
    const WinThreadErrorModeGuard errorModeGuard;
    if (MoveFileExW(source.c_str(), destination.c_str(), MOVEFILE_WRITE_THROUGH) != FALSE) {
        return {};
    }
    return std::error_code(static_cast<int>(GetLastError()), std::system_category());
#elif defined(__APPLE__)
    if (::renamex_np(source.c_str(), destination.c_str(), RENAME_EXCL) == 0) {
        return {};
    }
    return std::error_code(errno, std::generic_category());
#elif defined(__linux__)
    if (::syscall(SYS_renameat2, AT_FDCWD, source.c_str(), AT_FDCWD, destination.c_str(), RENAME_NOREPLACE) == 0) {
        return {};
    }
    const int err = errno;
    if (err != EINVAL && err != ENOSYS && err != EOPNOTSUPP) {
        return std::error_code(err, std::generic_category());
    }

    // Fallback for FUSE / older non-RENAME_NOREPLACE filesystem drivers on Linux.
    struct stat existing{};
    if (::lstat(destination.c_str(), &existing) == 0) {
        return std::make_error_code(std::errc::file_exists);
    }
    if (errno != ENOENT) {
        return std::error_code(errno, std::generic_category());
    }

    struct stat srcStat{};
    if (::lstat(source.c_str(), &srcStat) == 0 && !S_ISDIR(srcStat.st_mode)) {
        if (::link(source.c_str(), destination.c_str()) == 0) {
            if (::unlink(source.c_str()) == 0) {
                return {};
            }
            const int unlinkErr = errno;
            (void)::unlink(destination.c_str());
            return std::error_code(unlinkErr, std::generic_category());
        }
        if (errno == EEXIST) {
            return std::make_error_code(std::errc::file_exists);
        }
        if (errno != EPERM && errno != EOPNOTSUPP && errno != ENOTSUP && errno != EXDEV && errno != EMLINK) {
            return std::error_code(errno, std::generic_category());
        }
    }

    if (::lstat(destination.c_str(), &existing) == 0) {
        return std::make_error_code(std::errc::file_exists);
    }
    if (::rename(source.c_str(), destination.c_str()) == 0) {
        return {};
    }
    return std::error_code(errno, std::generic_category());
#else
    std::error_code ec;
    if (fs::exists(fs::symlink_status(destination, ec))) {
        return std::make_error_code(std::errc::file_exists);
    }
    fs::rename(source, destination, ec);
    return ec;
#endif
}

std::error_code AtomicRenameReplace(const fs::path& source, const fs::path& destination) {
#if defined(_WIN32)
    const WinThreadErrorModeGuard errorModeGuard;
    if (MoveFileExW(source.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE) {
        return {};
    }
    return std::error_code(static_cast<int>(GetLastError()), std::system_category());
#else
    if (::rename(source.c_str(), destination.c_str()) == 0) {
        return {};
    }
    return std::error_code(errno, std::generic_category());
#endif
}

std::error_code CaseOnlyRename(const fs::path& source, const fs::path& destination,
                               const FileIdentity& expectedIdentity) {
    std::error_code checkEc;
    const FileIdentity currentTarget = InspectPath(destination, false, checkEc);
    if (checkEc || !currentTarget.SameEntry(expectedIdentity)) {
        return std::make_error_code(std::errc::file_exists);
    }

    // Try direct case-changing rename first (works atomically on APFS, HFS+, NTFS).
    const std::error_code directEc = AtomicRenameNoReplace(source, destination);
    if (!directEc) {
        std::error_code verifyEc;
        const fs::directory_iterator begin(source.parent_path(), verifyEc);
        if (!verifyEc && std::any_of(begin, fs::directory_iterator{}, [&](const fs::directory_entry& entry) {
                return entry.path().filename() == destination.filename();
            })) {
            return {};
        }
    }

    // Two-step sibling hop for FAT32 / SMB drivers that treat single-step case-only rename as a no-op or EEXIST.
    const fs::path hop = MakeStagingPath(source.parent_path(), "casehop");
    std::error_code hopEc = AtomicRenameNoReplace(source, hop);
    if (hopEc) {
        return hopEc;
    }
    std::error_code finalEc = AtomicRenameNoReplace(hop, destination);
    if (finalEc) {
        (void)AtomicRenameNoReplace(hop, source);
        return finalEc;
    }
    return {};
}

std::error_code SyncDirectory(const fs::path& directory) {
#if defined(_WIN32)
    (void)directory;
    return {};
#else
    const fs::path dirPath = directory.empty() ? fs::path{"."} : directory;
    int openFlags = O_RDONLY | O_CLOEXEC;
#ifdef O_DIRECTORY
    openFlags |= O_DIRECTORY;
#endif
    PosixFd dirFd(::open(dirPath.c_str(), openFlags));
    if (dirFd.Get() < 0) {
        if (errno == EINVAL || errno == EACCES || errno == EPERM) {
            return {};
        }
        return std::error_code(errno, std::generic_category());
    }
    return FlushPosixFd(dirFd.Get());
#endif
}

std::error_code CreateExclusiveEmptyFile(const std::filesystem::path& path, bool syncParent) {
#if defined(_WIN32)
    const WinThreadErrorModeGuard errorModeGuard;
    (void)syncParent;
    WinHandle file(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file.Valid()) {
        return std::error_code(static_cast<int>(GetLastError()), std::system_category());
    }
    return {};
#else
    PosixFd fd(::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666));
    if (fd.Get() < 0) {
        return std::error_code(errno, std::generic_category());
    }
    if (syncParent) {
        const std::error_code flushEc = FlushPosixFd(fd.Get());
        if (flushEc) {
            fd.Close();
            (void)::unlink(path.c_str());
            return flushEc;
        }
    }
    if (fd.CloseWithCheck() != 0) {
        const int err = errno;
        (void)::unlink(path.c_str());
        return std::error_code(err, std::generic_category());
    }
    if (syncParent) {
        (void)SyncDirectory(path.parent_path());
    }
    return {};
#endif
}

CopyFileOutcome CopyRegularFileToStaging(const fs::path& source, const fs::path& stagedDestination,
                                         const VolumeInfo& destinationVolume, const TransferOptions& options,
                                         const ChunkProgressHandler& handleProgress) {
    CopyFileOutcome outcome;
    if (handleProgress && !handleProgress(0, 0)) {
        outcome.error = std::make_error_code(std::errc::operation_canceled);
        outcome.errorKind = FileErrorKind::Cancelled;
        return outcome;
    }

#if defined(_WIN32)
    const WinThreadErrorModeGuard errorModeGuard;
    WinHandle srcHandle(CreateFileW(source.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                    OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!srcHandle.Valid()) {
        outcome.error = std::error_code(static_cast<int>(GetLastError()), std::system_category());
        outcome.errorKind = ClassifyError(outcome.error);
        return outcome;
    }

    BY_HANDLE_FILE_INFORMATION srcInfo{};
    if (GetFileInformationByHandle(srcHandle.Get(), &srcInfo) == FALSE) {
        outcome.error = std::error_code(static_cast<int>(GetLastError()), std::system_category());
        outcome.errorKind = ClassifyError(outcome.error);
        return outcome;
    }
    outcome.sourceIdentity = IdentityFromWinHandleInfo(srcInfo, source);
    if (!outcome.sourceIdentity.isRegularFile) {
        outcome.error = std::make_error_code(std::errc::operation_not_supported);
        outcome.errorKind =
            outcome.sourceIdentity.isDirectory ? FileErrorKind::IsADirectory : FileErrorKind::SpecialFileUnsupported;
        return outcome;
    }

    if (outcome.sourceIdentity.size > destinationVolume.capabilities.maxFileSize) {
        outcome.error = std::make_error_code(std::errc::file_too_large);
        outcome.errorKind = FileErrorKind::FileTooLargeForFilesystem;
        outcome.diagnostic = "File exceeds target filesystem maximum single-file size limit.";
        return outcome;
    }

    WinHandle dstHandle(CreateFileW(stagedDestination.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                    FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!dstHandle.Valid()) {
        outcome.error = std::error_code(static_cast<int>(GetLastError()), std::system_category());
        outcome.errorKind = ClassifyError(outcome.error);
        return outcome;
    }

    auto cleanupStage = [&]() {
        dstHandle.Close();
        (void)DeleteFileW(stagedDestination.c_str());
    };

    const bool periodicSync = ShouldSyncPeriodically(destinationVolume, options.durability);
    const std::size_t chunkSize = (destinationVolume.capabilities.removable || destinationVolume.capabilities.network)
                                      ? kRemovableCopyChunkBytes
                                      : kLocalCopyChunkBytes;
    std::vector<char> buffer(chunkSize);
    std::uintmax_t copied = 0;
    std::uintmax_t sinceLastFlush = 0;
    const std::uintmax_t totalSize = outcome.sourceIdentity.size;

    if (handleProgress && !handleProgress(0, totalSize)) {
        cleanupStage();
        outcome.error = std::make_error_code(std::errc::operation_canceled);
        outcome.errorKind = FileErrorKind::Cancelled;
        return outcome;
    }

    while (true) {
        DWORD bytesRead = 0;
        if (ReadFile(srcHandle.Get(), buffer.data(), static_cast<DWORD>(buffer.size()), &bytesRead, nullptr) == FALSE) {
            outcome.error = std::error_code(static_cast<int>(GetLastError()), std::system_category());
            outcome.errorKind = ClassifyError(outcome.error);
            cleanupStage();
            return outcome;
        }
        if (bytesRead == 0) {
            break;
        }

        DWORD totalWritten = 0;
        while (totalWritten < bytesRead) {
            DWORD writtenNow = 0;
            if (WriteFile(dstHandle.Get(), buffer.data() + totalWritten, bytesRead - totalWritten, &writtenNow,
                          nullptr) == FALSE) {
                outcome.error = std::error_code(static_cast<int>(GetLastError()), std::system_category());
                outcome.errorKind = ClassifyError(outcome.error);
                cleanupStage();
                return outcome;
            }
            totalWritten += writtenNow;
        }

        copied += totalWritten;
        sinceLastFlush += totalWritten;

        if (periodicSync && sinceLastFlush >= kPeriodicFlushIntervalBytes) {
            if (FlushFileBuffers(dstHandle.Get()) == FALSE) {
                outcome.error = std::error_code(static_cast<int>(GetLastError()), std::system_category());
                outcome.errorKind = ClassifyError(outcome.error);
                cleanupStage();
                return outcome;
            }
            sinceLastFlush = 0;
        }

        if (handleProgress && !handleProgress(copied, std::max(totalSize, copied))) {
            cleanupStage();
            outcome.error = std::make_error_code(std::errc::operation_canceled);
            outcome.errorKind = FileErrorKind::Cancelled;
            return outcome;
        }
    }

    if (options.preserveTimestamps) {
        const FILETIME mtime = NsToFileTime(outcome.sourceIdentity.mtimeNs);
        if (SetFileTime(dstHandle.Get(), nullptr, nullptr, &mtime) == FALSE) {
            outcome.warnings.emplace_back("Could not preserve modification timestamp on target volume.");
        }
    }

    if (periodicSync) {
        if (FlushFileBuffers(dstHandle.Get()) == FALSE) {
            outcome.error = std::error_code(static_cast<int>(GetLastError()), std::system_category());
            outcome.errorKind = ClassifyError(outcome.error);
            cleanupStage();
            return outcome;
        }
    }

    dstHandle.Close();

    DWORD targetAttrs = FILE_ATTRIBUTE_NORMAL;
    if (options.preservePermissions && (outcome.sourceIdentity.winAttributes & FILE_ATTRIBUTE_READONLY) != 0) {
        targetAttrs = FILE_ATTRIBUTE_READONLY;
    }
    (void)SetFileAttributesW(stagedDestination.c_str(), targetAttrs);

    BY_HANDLE_FILE_INFORMATION afterInfo{};
    if (GetFileInformationByHandle(srcHandle.Get(), &afterInfo) != FALSE) {
        const FileIdentity afterId = IdentityFromWinHandleInfo(afterInfo, source);
        if (!afterId.UnchangedSince(outcome.sourceIdentity)) {
            outcome.sourceChangedDuringCopy = true;
        }
    }

    outcome.bytesCopied = copied;
    return outcome;

#else  // POSIX (macOS & Linux)

    // O_NOFOLLOW | O_NONBLOCK prevents following a race-swapped symlink or blocking forever on a named FIFO.
    int openFlags = O_RDONLY | O_CLOEXEC | O_NONBLOCK;
#ifdef O_NOFOLLOW
    openFlags |= O_NOFOLLOW;
#endif
    PosixFd srcFd(::open(source.c_str(), openFlags));
    if (srcFd.Get() < 0) {
        const int err = errno;
        outcome.error = std::error_code(err, std::generic_category());
        outcome.errorKind = ClassifyError(outcome.error);
        return outcome;
    }

    struct stat srcStat{};
    if (::fstat(srcFd.Get(), &srcStat) != 0) {
        outcome.error = std::error_code(errno, std::generic_category());
        outcome.errorKind = ClassifyError(outcome.error);
        return outcome;
    }
    outcome.sourceIdentity = IdentityFromPosixStat(srcStat, source);
    if (!outcome.sourceIdentity.isRegularFile) {
        outcome.error = std::make_error_code(std::errc::operation_not_supported);
        outcome.errorKind =
            outcome.sourceIdentity.isDirectory ? FileErrorKind::IsADirectory : FileErrorKind::SpecialFileUnsupported;
        return outcome;
    }

    // Clear O_NONBLOCK now that we have verified the file descriptor refers to an ordinary regular file.
    const int currentFlags = ::fcntl(srcFd.Get(), F_GETFL);
    if (currentFlags >= 0 && (currentFlags & O_NONBLOCK) != 0) {
        (void)::fcntl(srcFd.Get(), F_SETFL, currentFlags & ~O_NONBLOCK);
    }

    if (outcome.sourceIdentity.size > destinationVolume.capabilities.maxFileSize) {
        outcome.error = std::make_error_code(std::errc::file_too_large);
        outcome.errorKind = FileErrorKind::FileTooLargeForFilesystem;
        outcome.diagnostic = "File exceeds target filesystem maximum single-file size limit (e.g. FAT32 4 GiB - 1 B).";
        return outcome;
    }

    const std::uintmax_t totalSize = outcome.sourceIdentity.size;
    if (handleProgress && !handleProgress(0, totalSize)) {
        outcome.error = std::make_error_code(std::errc::operation_canceled);
        outcome.errorKind = FileErrorKind::Cancelled;
        return outcome;
    }

#if defined(__APPLE__)
    // Fast same-volume APFS copy-on-write clone when enabled.
    if (options.useCopyOnWriteClone && outcome.sourceIdentity.volumeId == destinationVolume.volumeId &&
        destinationVolume.capabilities.supportsCopyOnWrite) {
        if (::clonefile(source.c_str(), stagedDestination.c_str(), CLONE_NOFOLLOW) == 0) {
            if (!options.preservePermissions) {
                (void)::chmod(stagedDestination.c_str(), 0644);
            }
            if (!options.preserveTimestamps) {
                struct timespec nowTimes[2]{};
                nowTimes[0].tv_nsec = UTIME_NOW;
                nowTimes[1].tv_nsec = UTIME_NOW;
                (void)::utimensat(AT_FDCWD, stagedDestination.c_str(), nowTimes, AT_SYMLINK_NOFOLLOW);
            }
            struct stat afterCloneStat{};
            if (::fstat(srcFd.Get(), &afterCloneStat) == 0) {
                const FileIdentity afterId = IdentityFromPosixStat(afterCloneStat, source);
                if (!afterId.UnchangedSince(outcome.sourceIdentity)) {
                    outcome.sourceChangedDuringCopy = true;
                }
            }
            if (handleProgress && !handleProgress(totalSize, totalSize)) {
                (void)::unlink(stagedDestination.c_str());
                outcome.error = std::make_error_code(std::errc::operation_canceled);
                outcome.errorKind = FileErrorKind::Cancelled;
                return outcome;
            }
            outcome.bytesCopied = totalSize;
            return outcome;
        }
    }
#endif

    // Create staging file with owner read/write (0600); final permissions are applied once data transfer finishes.
    PosixFd dstFd(::open(stagedDestination.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600));
    if (dstFd.Get() < 0) {
        outcome.error = std::error_code(errno, std::generic_category());
        outcome.errorKind = ClassifyError(outcome.error);
        return outcome;
    }

    auto cleanupStage = [&]() {
        dstFd.Close();
        (void)::unlink(stagedDestination.c_str());
    };

    const bool periodicSync = ShouldSyncPeriodically(destinationVolume, options.durability);

    auto streamPosixData = [&]() -> bool {
#if defined(__linux__) && defined(FICLONE)
        if (options.useCopyOnWriteClone && outcome.sourceIdentity.volumeId == destinationVolume.volumeId &&
            destinationVolume.capabilities.supportsCopyOnWrite) {
            if (::ioctl(dstFd.Get(), FICLONE, srcFd.Get()) == 0) {
                outcome.bytesCopied = totalSize;
                if (handleProgress && !handleProgress(totalSize, totalSize)) {
                    cleanupStage();
                    outcome.error = std::make_error_code(std::errc::operation_canceled);
                    outcome.errorKind = FileErrorKind::Cancelled;
                    return false;
                }
                return true;
            }
        }
#endif

        const std::size_t chunkSize =
            (destinationVolume.capabilities.removable || destinationVolume.capabilities.ejectable ||
             destinationVolume.capabilities.network)
                ? kRemovableCopyChunkBytes
                : kLocalCopyChunkBytes;

        std::uintmax_t copied = 0;
        std::uintmax_t sinceLastFlush = 0;
        std::vector<char> buffer;

#if defined(__linux__)
        bool canUseCopyFileRange = true;
#endif

        while (true) {
            ssize_t transferredThisStep = 0;

#if defined(__linux__)
            if (canUseCopyFileRange) {
                const ssize_t cfr = ::copy_file_range(srcFd.Get(), nullptr, dstFd.Get(), nullptr, chunkSize, 0);
                if (cfr > 0) {
                    transferredThisStep = cfr;
                } else if (cfr == 0) {
                    break;
                } else {
                    if (errno == EINTR) {
                        continue;
                    }
                    if (copied == 0 && (errno == EXDEV || errno == EINVAL || errno == ENOSYS || errno == EOPNOTSUPP ||
                                        errno == EBADF)) {
                        canUseCopyFileRange = false;
                    } else {
                        outcome.error = std::error_code(errno, std::generic_category());
                        outcome.errorKind = ClassifyError(outcome.error);
                        cleanupStage();
                        return false;
                    }
                }
            }
            if (transferredThisStep == 0)
#endif
            {
                if (buffer.empty()) {
                    buffer.resize(chunkSize);
                }
                ssize_t bytesRead = 0;
                while (true) {
                    bytesRead = ::read(srcFd.Get(), buffer.data(), buffer.size());
                    if (bytesRead < 0 && errno == EINTR) {
                        continue;
                    }
                    break;
                }
                if (bytesRead < 0) {
                    outcome.error = std::error_code(errno, std::generic_category());
                    outcome.errorKind = ClassifyError(outcome.error);
                    cleanupStage();
                    return false;
                }
                if (bytesRead == 0) {
                    break;
                }

                ssize_t offset = 0;
                while (offset < bytesRead) {
                    const ssize_t written =
                        ::write(dstFd.Get(), buffer.data() + offset, static_cast<std::size_t>(bytesRead - offset));
                    if (written < 0) {
                        if (errno == EINTR) {
                            continue;
                        }
                        outcome.error = std::error_code(errno, std::generic_category());
                        outcome.errorKind = ClassifyError(outcome.error);
                        cleanupStage();
                        return false;
                    }
                    offset += written;
                }
                transferredThisStep = bytesRead;
            }

            copied += static_cast<std::uintmax_t>(transferredThisStep);
            sinceLastFlush += static_cast<std::uintmax_t>(transferredThisStep);

            if (periodicSync && sinceLastFlush >= kPeriodicFlushIntervalBytes) {
                const std::error_code flushEc = FlushPosixFd(dstFd.Get());
                if (flushEc) {
                    outcome.error = flushEc;
                    outcome.errorKind = ClassifyError(flushEc);
                    cleanupStage();
                    return false;
                }
                sinceLastFlush = 0;
            }

            if (handleProgress && !handleProgress(copied, std::max(totalSize, copied))) {
                cleanupStage();
                outcome.error = std::make_error_code(std::errc::operation_canceled);
                outcome.errorKind = FileErrorKind::Cancelled;
                return false;
            }
        }

        outcome.bytesCopied = copied;
        return true;
    };

    if (!streamPosixData()) {
        return outcome;
    }

#if defined(__APPLE__)
    if (options.preservePermissions) {
        // Best-effort extended attributes / ACL copy; FAT32/exFAT/SMB commonly return ENOTSUP/EPERM.
        if (::fcopyfile(srcFd.Get(), dstFd.Get(), nullptr, COPYFILE_METADATA) != 0) {
            if (errno != ENOTSUP && errno != EOPNOTSUPP && errno != EPERM && errno != EACCES && errno != EINVAL) {
                outcome.warnings.emplace_back("Extended metadata could not be copied to target volume.");
            }
        }
    }
#endif

    if (options.preservePermissions) {
        const mode_t mode = static_cast<mode_t>(outcome.sourceIdentity.posixMode & 07777U);
        if (::fchmod(dstFd.Get(), mode) != 0) {
            if (destinationVolume.capabilities.supportsPermissions) {
                outcome.warnings.emplace_back("Could not preserve POSIX file mode bits on target volume.");
            }
        }
    } else {
        (void)::fchmod(dstFd.Get(), 0644);
    }

    if (options.preserveTimestamps) {
        struct timespec times[2]{};
        times[0].tv_nsec = UTIME_NOW;
        times[1] = TimespecFromNs(outcome.sourceIdentity.mtimeNs);
        if (::futimens(dstFd.Get(), times) != 0) {
            outcome.warnings.emplace_back("Could not preserve modification timestamp on target volume.");
        }
    }

    if (periodicSync) {
        const std::error_code flushEc = FlushPosixFd(dstFd.Get());
        if (flushEc) {
            outcome.error = flushEc;
            outcome.errorKind = ClassifyError(flushEc);
            cleanupStage();
            return outcome;
        }
    }

    // Always inspect close() return status: NFS/SMB/FUSE can report deferred writeback failures at close().
    if (dstFd.CloseWithCheck() != 0) {
        const int err = errno;
        (void)::unlink(stagedDestination.c_str());
        outcome.error = std::error_code(err, std::generic_category());
        outcome.errorKind = ClassifyError(outcome.error);
        return outcome;
    }

    struct stat afterStat{};
    if (::fstat(srcFd.Get(), &afterStat) == 0) {
        const FileIdentity afterId = IdentityFromPosixStat(afterStat, source);
        if (!afterId.UnchangedSince(outcome.sourceIdentity)) {
            outcome.sourceChangedDuringCopy = true;
        }
    }

    return outcome;
#endif
}

void ApplyDirectoryMetadata(const fs::path& destinationDir, const FileIdentity& sourceIdentity,
                            const TransferOptions& options, std::vector<std::string>& warnings) {
#if defined(_WIN32)
    const WinThreadErrorModeGuard errorModeGuard;
    if (options.preserveTimestamps) {
        WinHandle dirHandle(CreateFileW(destinationDir.c_str(), FILE_WRITE_ATTRIBUTES,
                                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        if (dirHandle.Valid()) {
            const FILETIME mtime = NsToFileTime(sourceIdentity.mtimeNs);
            if (SetFileTime(dirHandle.Get(), nullptr, nullptr, &mtime) == FALSE) {
                warnings.emplace_back("Could not preserve directory modification timestamp.");
            }
        }
    }
    if (options.preservePermissions && (sourceIdentity.winAttributes & FILE_ATTRIBUTE_READONLY) != 0) {
        (void)SetFileAttributesW(destinationDir.c_str(), FILE_ATTRIBUTE_READONLY);
    }
#else
    if (options.preserveTimestamps) {
        struct timespec times[2]{};
        times[0].tv_nsec = UTIME_NOW;
        times[1] = TimespecFromNs(sourceIdentity.mtimeNs);
        if (::utimensat(AT_FDCWD, destinationDir.c_str(), times, AT_SYMLINK_NOFOLLOW) != 0) {
            if (errno != ENOTSUP && errno != EOPNOTSUPP && errno != EPERM) {
                warnings.emplace_back("Could not preserve directory modification timestamp.");
            }
        }
    }
    if (options.preservePermissions && sourceIdentity.posixMode != 0) {
        const mode_t mode = static_cast<mode_t>(sourceIdentity.posixMode & 07777U);
        if (::chmod(destinationDir.c_str(), mode) != 0) {
            if (errno != ENOTSUP && errno != EOPNOTSUPP && errno != EPERM) {
                warnings.emplace_back("Could not preserve directory permissions.");
            }
        }
    }
#endif
}

void ClearReadOnlyAttribute(const fs::path& path) noexcept {
#if defined(_WIN32)
    const WinThreadErrorModeGuard errorModeGuard;
    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY) != 0) {
        (void)SetFileAttributesW(path.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
    }
#else
    struct stat st{};
    if (::lstat(path.c_str(), &st) == 0 && !S_ISLNK(st.st_mode)) {
#if defined(__APPLE__)
        if ((st.st_flags & UF_IMMUTABLE) != 0) {
            (void)::lchflags(path.c_str(), st.st_flags & ~static_cast<unsigned int>(UF_IMMUTABLE));
        }
#endif
        const mode_t writableMode =
            static_cast<mode_t>((st.st_mode & 07777U) | S_IWUSR | (S_ISDIR(st.st_mode) ? (S_IRUSR | S_IXUSR) : 0));
        (void)::chmod(path.c_str(), writableMode);
    }
#endif
}

std::error_code RemoveVerifiedRegularFile(const fs::path& path, const FileIdentity& expectedIdentity,
                                          bool clearReadOnly) {
    std::error_code inspectEc;
    const FileIdentity current = InspectPath(path, false, inspectEc);
    if (inspectEc) {
        return inspectEc;
    }
    if (!current.UnchangedSince(expectedIdentity)) {
        return std::make_error_code(std::errc::device_or_resource_busy);
    }
    if (clearReadOnly && current.isReadOnly) {
        ClearReadOnlyAttribute(path);
    }

#if defined(_WIN32)
    const WinThreadErrorModeGuard errorModeGuard;
    if (DeleteFileW(path.c_str()) != FALSE) {
        return {};
    }
    return std::error_code(static_cast<int>(GetLastError()), std::system_category());
#else
    if (::unlink(path.c_str()) == 0) {
        return {};
    }
    return std::error_code(errno, std::generic_category());
#endif
}

std::error_code RemoveLinkOrEmptyDirectoryNoFollow(const fs::path& path, bool clearReadOnly) {
    std::error_code inspectEc;
    const FileIdentity current = InspectPath(path, false, inspectEc);
    if (inspectEc) {
        return inspectEc;
    }
    if (clearReadOnly && current.isReadOnly && !current.isSymlink) {
        ClearReadOnlyAttribute(path);
    }

#if defined(_WIN32)
    const WinThreadErrorModeGuard errorModeGuard;
    const DWORD attrs = current.winAttributes;
    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        // RemoveDirectoryW deletes both empty directories and directory junctions/symlinks without touching targets.
        if (RemoveDirectoryW(path.c_str()) != FALSE) {
            return {};
        }
        return std::error_code(static_cast<int>(GetLastError()), std::system_category());
    }
    if (DeleteFileW(path.c_str()) != FALSE) {
        return {};
    }
    return std::error_code(static_cast<int>(GetLastError()), std::system_category());
#else
    if (current.isDirectory) {
        if (::rmdir(path.c_str()) == 0) {
            return {};
        }
        return std::error_code(errno, std::generic_category());
    }
    if (::unlink(path.c_str()) == 0) {
        return {};
    }
    return std::error_code(errno, std::generic_category());
#endif
}

#if defined(_WIN32)

namespace {

template <typename T>
class ComPtr final {
   public:
    ComPtr() = default;
    ~ComPtr() {
        if (m_ptr != nullptr) {
            m_ptr->Release();
        }
    }

    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    [[nodiscard]] T* Get() const noexcept {
        return m_ptr;
    }

    [[nodiscard]] T** Put() noexcept {
        return &m_ptr;
    }

   private:
    T* m_ptr = nullptr;
};

class ComScope final {
   public:
    ComScope() noexcept : m_hr(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {
        if (m_hr == RPC_E_CHANGED_MODE) {
            m_uninit = false;
            m_hr = S_OK;
        } else {
            m_uninit = SUCCEEDED(m_hr);
        }
    }

    ~ComScope() {
        if (m_uninit) {
            CoUninitialize();
        }
    }

    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;

    [[nodiscard]] HRESULT Result() const noexcept {
        return m_hr;
    }

   private:
    HRESULT m_hr = E_FAIL;
    bool m_uninit = false;
};

// Enforces strict Recycle-Bin-only deletion on Windows (refuses removable/network drives that lack a Recycle Bin).
class StrictRecycleProgressSink final : public IFileOperationProgressSink {
   public:
    explicit StrictRecycleProgressSink(const CancelCheckHandler& handleIsCancelled)
        : m_handleIsCancelled(handleIsCancelled) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (ppvObject == nullptr) {
            return E_POINTER;
        }
        if (riid == IID_IUnknown || riid == IID_IFileOperationProgressSink) {
            *ppvObject = static_cast<IFileOperationProgressSink*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return m_refCount.fetch_add(1, std::memory_order_relaxed) + 1U;
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG remaining = m_refCount.fetch_sub(1, std::memory_order_acq_rel) - 1U;
        if (remaining == 0U) {
            delete this;
        }
        return remaining;
    }

    HRESULT STDMETHODCALLTYPE StartOperations() override {
        return CheckCancelled();
    }
    HRESULT STDMETHODCALLTYPE FinishOperations(HRESULT) override {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PreRenameItem(DWORD, IShellItem*, LPCWSTR) override {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE PreDeleteItem(DWORD dwFlags, IShellItem*) override {
        const HRESULT cancelHr = CheckCancelled();
        if (FAILED(cancelHr)) {
            return cancelHr;
        }
        if ((dwFlags & TSF_DELETE_RECYCLE_IF_POSSIBLE) == 0) {
            m_recycleUnavailable = true;
            return COPYENGINE_E_RECYCLE_BIN_NOT_FOUND;
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE PostDeleteItem(DWORD, IShellItem*, HRESULT, IShellItem* psiNewlyCreated) override {
        if (psiNewlyCreated != nullptr) {
            PWSTR rawPath = nullptr;
            if (SUCCEEDED(psiNewlyCreated->GetDisplayName(SIGDN_FILESYSPATH, &rawPath)) && rawPath != nullptr) {
                m_recycledPath = fs::path(rawPath);
                CoTaskMemFree(rawPath);
            }
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE PreNewItem(DWORD, IShellItem*, LPCWSTR) override {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE UpdateProgress(UINT, UINT) override {
        return CheckCancelled();
    }
    HRESULT STDMETHODCALLTYPE ResetTimer() override {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PauseTimer() override {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ResumeTimer() override {
        return S_OK;
    }

    [[nodiscard]] bool RecycleUnavailable() const noexcept {
        return m_recycleUnavailable;
    }

    [[nodiscard]] const fs::path& RecycledPath() const noexcept {
        return m_recycledPath;
    }

   private:
    HRESULT CheckCancelled() const {
        if (m_handleIsCancelled && m_handleIsCancelled()) {
            return COPYENGINE_E_USER_CANCELLED;
        }
        return S_OK;
    }

    std::atomic<ULONG> m_refCount{1};
    const CancelCheckHandler& m_handleIsCancelled;
    bool m_recycleUnavailable = false;
    fs::path m_recycledPath;
};

}  // namespace

#endif  // defined(_WIN32)

#if defined(__linux__) && !defined(ROTTOOLS_HAVE_GIO)

namespace {

std::string UrlEncodeTrashPath(const std::string& raw) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string encoded;
    encoded.reserve(raw.size());
    for (unsigned char c : raw) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
            c == '.' || c == '~' || c == '/') {
            encoded.push_back(static_cast<char>(c));
        } else {
            encoded.push_back('%');
            encoded.push_back(kHex[(c >> 4U) & 0x0FU]);
            encoded.push_back(kHex[c & 0x0FU]);
        }
    }
    return encoded;
}

std::string CurrentIsoLocalTimestamp() {
    const std::time_t now = std::time(nullptr);
    struct tm localTm{};
    ::localtime_r(&now, &localTm);
    std::array<char, 32> buf{};
    std::strftime(buf.data(), buf.size(), "%Y-%m-%dT%H:%M:%S", &localTm);
    return std::string(buf.data());
}

TrashOutcome MoveToXdgSpecTrash(const fs::path& path) {
    TrashOutcome outcome;
    std::error_code ec;
    const fs::path absPath = fs::absolute(path, ec);
    if (ec) {
        outcome.error = ec;
        outcome.errorKind = ClassifyError(ec);
        return outcome;
    }

    const FileIdentity itemId = InspectPath(absPath, false, ec);
    if (ec) {
        outcome.error = ec;
        outcome.errorKind = ClassifyError(ec);
        return outcome;
    }

    fs::path trashRoot;
    const char* xdgDataHome = std::getenv("XDG_DATA_HOME");
    const char* home = std::getenv("HOME");
    fs::path homeTrash;
    if (xdgDataHome != nullptr && xdgDataHome[0] != '\0') {
        homeTrash = fs::path(xdgDataHome) / "Trash";
    } else if (home != nullptr && home[0] != '\0') {
        homeTrash = fs::path(home) / ".local" / "share" / "Trash";
    }

    if (!homeTrash.empty()) {
        std::error_code homeEc;
        const VolumeInfo homeVol = QueryVolumeInfo(homeTrash, homeEc);
        if (!homeEc && homeVol.volumeId == itemId.volumeId) {
            trashRoot = homeTrash;
        }
    }

    if (trashRoot.empty()) {
        // Same-volume topdir trash per FreeDesktop Trash Specification v1.0 for removable/external mounts.
        const VolumeInfo itemVol = QueryVolumeInfo(absPath, ec);
        if (ec || itemVol.capabilities.readOnly) {
            outcome.error = ec ? ec : std::make_error_code(std::errc::read_only_file_system);
            outcome.errorKind =
                itemVol.capabilities.readOnly ? FileErrorKind::ReadOnlyFilesystem : FileErrorKind::TrashUnavailable;
            return outcome;
        }

        const std::string uidStr = std::to_string(::geteuid());
        const fs::path sharedTopTrash = itemVol.mountPoint / ".Trash";
        struct stat topSt{};
        if (::lstat(sharedTopTrash.c_str(), &topSt) == 0 && S_ISDIR(topSt.st_mode) && !S_ISLNK(topSt.st_mode) &&
            (topSt.st_mode & S_ISVTX) != 0) {
            trashRoot = sharedTopTrash / uidStr;
        } else {
            trashRoot = itemVol.mountPoint / (".Trash-" + uidStr);
        }
    }

    const fs::path infoDir = trashRoot / "info";
    const fs::path filesDir = trashRoot / "files";
    fs::create_directories(infoDir, ec);
    if (!ec) {
        fs::create_directories(filesDir, ec);
    }
    if (ec) {
        outcome.error = ec;
        outcome.errorKind = FileErrorKind::TrashUnavailable;
        outcome.diagnostic = "Unable to create FreeDesktop Trash directory on volume.";
        return outcome;
    }
    (void)::chmod(trashRoot.c_str(), 0700);

    const std::string baseName = absPath.filename().string();
    for (int attempt = 0; attempt < 10000; ++attempt) {
        const std::string candidate = attempt == 0 ? baseName : (baseName + "." + std::to_string(attempt));
        const fs::path infoFile = infoDir / (candidate + ".trashinfo");
        PosixFd infoFd(::open(infoFile.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600));
        if (infoFd.Get() < 0) {
            if (errno == EEXIST) {
                continue;
            }
            outcome.error = std::error_code(errno, std::generic_category());
            outcome.errorKind = FileErrorKind::TrashUnavailable;
            return outcome;
        }

        const std::string payload = "[Trash Info]\nPath=" + UrlEncodeTrashPath(absPath.string()) +
                                    "\nDeletionDate=" + CurrentIsoLocalTimestamp() + "\n";
        const ssize_t written = ::write(infoFd.Get(), payload.data(), payload.size());
        if (written != static_cast<ssize_t>(payload.size()) || infoFd.CloseWithCheck() != 0) {
            const int err = errno != 0 ? errno : EIO;
            infoFd.Close();
            (void)::unlink(infoFile.c_str());
            outcome.error = std::error_code(err, std::generic_category());
            outcome.errorKind = ClassifyError(outcome.error);
            return outcome;
        }

        const fs::path destInTrash = filesDir / candidate;
        const std::error_code moveEc = AtomicRenameNoReplace(absPath, destInTrash);
        if (moveEc) {
            (void)::unlink(infoFile.c_str());
            if (moveEc == std::errc::file_exists) {
                continue;
            }
            outcome.error = moveEc;
            outcome.errorKind =
                moveEc == std::errc::cross_device_link ? FileErrorKind::TrashUnavailable : ClassifyError(moveEc);
            return outcome;
        }

        outcome.trashedPath = destInTrash;
        return outcome;
    }

    outcome.error = std::make_error_code(std::errc::file_exists);
    outcome.errorKind = FileErrorKind::TrashUnavailable;
    return outcome;
}

}  // namespace

#endif  // defined(__linux__) && !defined(ROTTOOLS_HAVE_GIO)

TrashOutcome MoveToSystemTrash(const fs::path& path, const CancelCheckHandler& handleIsCancelled) {
    TrashOutcome outcome;
    if (handleIsCancelled && handleIsCancelled()) {
        outcome.error = std::make_error_code(std::errc::operation_canceled);
        outcome.errorKind = FileErrorKind::Cancelled;
        return outcome;
    }

#if defined(__APPLE__)
    return MoveToMacSystemTrash(path);

#elif defined(_WIN32)
    const WinThreadErrorModeGuard errorModeGuard;
    const ComScope com;
    if (FAILED(com.Result())) {
        outcome.error = std::error_code(static_cast<int>(com.Result()), std::system_category());
        outcome.errorKind = FileErrorKind::TrashUnavailable;
        return outcome;
    }

    std::error_code absEc;
    const fs::path absPath = fs::absolute(path, absEc);
    if (absEc) {
        outcome.error = absEc;
        outcome.errorKind = ClassifyError(absEc);
        return outcome;
    }

    ComPtr<IFileOperation> operation;
    HRESULT hr = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(operation.Put()));
    if (FAILED(hr)) {
        outcome.error = std::error_code(static_cast<int>(hr), std::system_category());
        outcome.errorKind = FileErrorKind::TrashUnavailable;
        return outcome;
    }

    constexpr DWORD kFlags =
        FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT | FOFX_EARLYFAILURE | FOFX_RECYCLEONDELETE;
    hr = operation.Get()->SetOperationFlags(kFlags);
    if (FAILED(hr)) {
        outcome.error = std::error_code(static_cast<int>(hr), std::system_category());
        outcome.errorKind = FileErrorKind::TrashUnavailable;
        return outcome;
    }

    auto* sink = new StrictRecycleProgressSink(handleIsCancelled);
    DWORD cookie = 0;
    const HRESULT adviseHr = operation.Get()->Advise(sink, &cookie);

    ComPtr<IShellItem> item;
    hr = SHCreateItemFromParsingName(absPath.c_str(), nullptr, IID_PPV_ARGS(item.Put()));
    if (SUCCEEDED(hr)) {
        hr = operation.Get()->DeleteItem(item.Get(), nullptr);
    }
    if (SUCCEEDED(hr)) {
        hr = operation.Get()->PerformOperations();
    }

    BOOL anyAborted = FALSE;
    (void)operation.Get()->GetAnyOperationsAborted(&anyAborted);
    const bool recycleUnavailable = sink->RecycleUnavailable();
    outcome.trashedPath = sink->RecycledPath();

    if (SUCCEEDED(adviseHr)) {
        (void)operation.Get()->Unadvise(cookie);
    }
    sink->Release();

    if (handleIsCancelled && handleIsCancelled()) {
        outcome.error = std::make_error_code(std::errc::operation_canceled);
        outcome.errorKind = FileErrorKind::Cancelled;
        return outcome;
    }
    if (recycleUnavailable || hr == COPYENGINE_E_RECYCLE_BIN_NOT_FOUND) {
        outcome.error = std::make_error_code(std::errc::operation_not_supported);
        outcome.errorKind = FileErrorKind::TrashUnavailable;
        outcome.diagnostic = "Recycle Bin is unavailable on this volume; refusing permanent deletion.";
        return outcome;
    }
    if (FAILED(hr)) {
        outcome.error = std::error_code(static_cast<int>(hr), std::system_category());
        outcome.errorKind = ClassifyError(outcome.error);
        if (outcome.errorKind == FileErrorKind::Unknown) {
            outcome.errorKind = FileErrorKind::TrashUnavailable;
        }
        return outcome;
    }
    if (anyAborted != FALSE) {
        outcome.error = std::make_error_code(std::errc::operation_canceled);
        outcome.errorKind = FileErrorKind::Cancelled;
        return outcome;
    }
    return outcome;

#elif defined(__linux__) && defined(ROTTOOLS_HAVE_GIO)
    GFile* file = g_file_new_for_path(path.c_str());
    GCancellable* cancellable = g_cancellable_new();
    if (file == nullptr || cancellable == nullptr) {
        if (file != nullptr) {
            g_object_unref(file);
        }
        if (cancellable != nullptr) {
            g_object_unref(cancellable);
        }
        outcome.error = std::make_error_code(std::errc::not_enough_memory);
        outcome.errorKind = FileErrorKind::Unknown;
        return outcome;
    }

    std::mutex watchMutex;
    std::condition_variable watchCv;
    bool finished = false;
    std::thread cancelWatcher([&]() {
        std::unique_lock<std::mutex> lock(watchMutex);
        while (!finished) {
            if (handleIsCancelled && handleIsCancelled()) {
                g_cancellable_cancel(cancellable);
                return;
            }
            watchCv.wait_for(lock, std::chrono::milliseconds(15));
        }
    });

    GError* gerr = nullptr;
    const gboolean ok = g_file_trash(file, cancellable, &gerr);
    {
        const std::lock_guard<std::mutex> lock(watchMutex);
        finished = true;
    }
    watchCv.notify_all();
    cancelWatcher.join();

    g_object_unref(cancellable);
    g_object_unref(file);

    if (ok != FALSE) {
        if (gerr != nullptr) {
            g_error_free(gerr);
        }
        return outcome;
    }

    if (gerr != nullptr) {
        if (gerr->message != nullptr) {
            outcome.diagnostic = gerr->message;
        }
        if (gerr->domain == G_IO_ERROR) {
            switch (static_cast<GIOErrorEnum>(gerr->code)) {
                case G_IO_ERROR_CANCELLED:
                    outcome.error = std::make_error_code(std::errc::operation_canceled);
                    outcome.errorKind = FileErrorKind::Cancelled;
                    break;
                case G_IO_ERROR_NOT_FOUND:
                    outcome.error = std::make_error_code(std::errc::no_such_file_or_directory);
                    outcome.errorKind = FileErrorKind::NotFound;
                    break;
                case G_IO_ERROR_PERMISSION_DENIED:
                    outcome.error = std::make_error_code(std::errc::permission_denied);
                    outcome.errorKind = FileErrorKind::PermissionDenied;
                    break;
                case G_IO_ERROR_READ_ONLY:
                    outcome.error = std::make_error_code(std::errc::read_only_file_system);
                    outcome.errorKind = FileErrorKind::ReadOnlyFilesystem;
                    break;
                case G_IO_ERROR_NO_SPACE:
                    outcome.error = std::make_error_code(std::errc::no_space_on_device);
                    outcome.errorKind = FileErrorKind::InsufficientSpace;
                    break;
                case G_IO_ERROR_NOT_SUPPORTED:
                default:
                    outcome.error = std::make_error_code(std::errc::operation_not_supported);
                    outcome.errorKind = FileErrorKind::TrashUnavailable;
                    break;
            }
        } else {
            outcome.error = std::make_error_code(std::errc::operation_not_supported);
            outcome.errorKind = FileErrorKind::TrashUnavailable;
        }
        g_error_free(gerr);
    } else {
        outcome.error = std::make_error_code(std::errc::operation_not_supported);
        outcome.errorKind = FileErrorKind::TrashUnavailable;
    }
    return outcome;

#elif defined(__linux__)
    return MoveToXdgSpecTrash(path);
#else
    outcome.error = std::make_error_code(std::errc::operation_not_supported);
    outcome.errorKind = FileErrorKind::TrashUnavailable;
    return outcome;
#endif
}

}  // namespace AsyncFileManager::Platform
