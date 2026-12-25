#import <Foundation/Foundation.h>

#include <cstring>
#include <string>
#include <system_error>

#include "PlatformFs.h"

namespace AsyncFileManager::Platform {
namespace {

class MacTrashErrorCategory final : public std::error_category {
   public:
    [[nodiscard]] const char* name() const noexcept override {
        return "macos.trash";
    }

    [[nodiscard]] std::string message(int code) const override {
        return "macOS Trash error (" + std::to_string(code) + ")";
    }
};

const std::error_category& GetMacTrashErrorCategory() {
    static const MacTrashErrorCategory category;
    return category;
}

}  // namespace

TrashOutcome MoveToMacSystemTrash(const std::filesystem::path& path) {
    TrashOutcome outcome;
    @autoreleasepool {
        const char* rawPath = path.c_str();
        if (rawPath == nullptr || std::strlen(rawPath) == 0) {
            outcome.error = std::make_error_code(std::errc::invalid_argument);
            outcome.errorKind = FileErrorKind::InvalidArgument;
            outcome.diagnostic = "Empty path cannot be moved to Trash.";
            return outcome;
        }

        NSFileManager* fileManager = [NSFileManager defaultManager];
        NSString* nsPath = [fileManager stringWithFileSystemRepresentation:rawPath length:std::strlen(rawPath)];
        if (nsPath == nil) {
            outcome.error = std::make_error_code(std::errc::invalid_argument);
            outcome.errorKind = FileErrorKind::InvalidArgument;
            outcome.diagnostic = "Path encoding could not be represented by Foundation.";
            return outcome;
        }

        // Preserve symlink identity: fileURLWithPath:isDirectory:NO avoids following a symlink leaf.
        NSURL* itemUrl = [NSURL fileURLWithPath:nsPath isDirectory:NO];
        NSURL* resultingUrl = nil;
        NSError* nsError = nil;

        // Synchronous on the calling worker thread (unlike NSWorkspace recycleURLs:, which posts its
        // completion block to an AppKit/main dispatch queue and can deadlock on shutdown join).
        const BOOL trashed = [fileManager trashItemAtURL:itemUrl resultingItemURL:&resultingUrl error:&nsError];
        if (trashed == YES) {
            if (resultingUrl != nil && resultingUrl.fileSystemRepresentation != nullptr) {
                outcome.trashedPath = std::filesystem::path(resultingUrl.fileSystemRepresentation);
            }
            return outcome;
        }

        if (nsError != nil) {
            if (nsError.localizedDescription != nil && nsError.localizedDescription.UTF8String != nullptr) {
                outcome.diagnostic = nsError.localizedDescription.UTF8String;
            }
            NSError* underlying = nsError.userInfo[NSUnderlyingErrorKey];
            if ([nsError.domain isEqualToString:NSPOSIXErrorDomain]) {
                outcome.error = std::error_code(static_cast<int>(nsError.code), std::generic_category());
                outcome.errorKind = ClassifyError(outcome.error);
            } else if (underlying != nil && [underlying.domain isEqualToString:NSPOSIXErrorDomain]) {
                outcome.error = std::error_code(static_cast<int>(underlying.code), std::generic_category());
                outcome.errorKind = ClassifyError(outcome.error);
            } else if ([nsError.domain isEqualToString:NSCocoaErrorDomain] &&
                       nsError.code == NSFeatureUnsupportedError) {
                outcome.error = std::make_error_code(std::errc::operation_not_supported);
                outcome.errorKind = FileErrorKind::TrashUnavailable;
            } else if ([nsError.domain isEqualToString:NSCocoaErrorDomain] &&
                       nsError.code == NSFileNoSuchFileError) {
                outcome.error = std::make_error_code(std::errc::no_such_file_or_directory);
                outcome.errorKind = FileErrorKind::NotFound;
            } else if ([nsError.domain isEqualToString:NSCocoaErrorDomain] &&
                       (nsError.code == NSFileWriteNoPermissionError ||
                        nsError.code == NSFileWriteVolumeReadOnlyError)) {
                outcome.error = std::make_error_code(nsError.code == NSFileWriteVolumeReadOnlyError
                                                         ? std::errc::read_only_file_system
                                                         : std::errc::permission_denied);
                outcome.errorKind = ClassifyError(outcome.error);
            } else {
                outcome.error = std::error_code(static_cast<int>(nsError.code), GetMacTrashErrorCategory());
                outcome.errorKind = FileErrorKind::TrashUnavailable;
            }
        } else {
            outcome.error = std::make_error_code(std::errc::operation_not_supported);
            outcome.errorKind = FileErrorKind::TrashUnavailable;
            outcome.diagnostic = "Volume does not support system Trash.";
        }

        if (outcome.errorKind == FileErrorKind::Unknown || outcome.errorKind == FileErrorKind::None) {
            outcome.errorKind = FileErrorKind::TrashUnavailable;
        }
        return outcome;
    }
}

}  // namespace AsyncFileManager::Platform
