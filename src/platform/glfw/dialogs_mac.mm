#import <Cocoa/Cocoa.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include "core/errors.hpp"
#include "desktop.hpp"

namespace vxl::platform {
namespace {

NSArray<UTType*>* content_types(const FileType& type) {
    UTType* t = [UTType typeWithFilenameExtension:@(type.extension.c_str())];
    return t ? @[ t ] : @[];
}

std::optional<std::filesystem::path> run(NSSavePanel* panel) {
    NSWindow* window = NSApp.keyWindow;
    const NSModalResponse response = [panel runModal];
    [window makeKeyAndOrderFront:nil];
    if (response != NSModalResponseOK) return std::nullopt;
    return std::filesystem::path(panel.URL.fileSystemRepresentation);
}

}  // namespace

std::optional<std::filesystem::path> show_open_dialog(const FileType& type) {
    NSOpenPanel* panel = [NSOpenPanel openPanel];
    panel.allowedContentTypes = content_types(type);
    return run(panel);
}

std::optional<std::filesystem::path> show_save_dialog(const FileType& type, const std::string& suggested_name) {
    NSSavePanel* panel = [NSSavePanel savePanel];
    panel.allowedContentTypes = content_types(type);
    panel.nameFieldStringValue = @(suggested_name.c_str());
    return run(panel);
}

std::filesystem::path settings_folder() {
    NSURL* folder = [NSFileManager.defaultManager URLsForDirectory:NSApplicationSupportDirectory inDomains:NSUserDomainMask].firstObject;
    if (!folder) throw FileError("cannot find the settings folder");
    return folder.fileSystemRepresentation;
}

std::filesystem::path bundled_python() { return std::filesystem::path(NSBundle.mainBundle.resourceURL.fileSystemRepresentation) / "renderers/bin/python3"; }

}  // namespace vxl::platform
