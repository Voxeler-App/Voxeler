#import <Cocoa/Cocoa.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include "core/errors.hpp"
#include "desktop.hpp"

namespace vxl::platform {
namespace {

NSArray<UTType*>* content_types(std::span<const std::string> extensions) {
    NSMutableArray<UTType*>* types = [NSMutableArray array];
    for (const std::string& e : extensions)
        if (UTType* t = [UTType typeWithFilenameExtension:@(e.c_str())]) [types addObject:t];
    return types;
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
    panel.allowedContentTypes = content_types(extensions_of(type));
    return run(panel);
}

std::optional<std::filesystem::path> show_save_dialog(const FileType& type, const std::string& suggested_name) {
    NSSavePanel* panel = [NSSavePanel savePanel];
    panel.allowedContentTypes = content_types({&type.extension, 1});
    panel.nameFieldStringValue = @(suggested_name.c_str());
    return run(panel);
}

std::optional<std::filesystem::path> show_folder_dialog() {
    NSOpenPanel* panel = [NSOpenPanel openPanel];
    panel.canChooseFiles = NO;
    panel.canChooseDirectories = YES;
    panel.canCreateDirectories = YES;
    return run(panel);
}

void show_page(const std::string& address) {
    if (![NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@(address.c_str())]]) throw FileError("cannot open " + address);
}

std::filesystem::path settings_folder() {
    NSURL* folder = [NSFileManager.defaultManager URLsForDirectory:NSApplicationSupportDirectory inDomains:NSUserDomainMask].firstObject;
    if (!folder) throw FileError("cannot find the settings folder");
    return folder.fileSystemRepresentation;
}

std::filesystem::path program_folder() { return std::filesystem::path(NSBundle.mainBundle.executableURL.fileSystemRepresentation).parent_path(); }

std::filesystem::path bundled_renderers() { return std::filesystem::path(NSBundle.mainBundle.resourceURL.fileSystemRepresentation) / "renderers"; }

}  // namespace vxl::platform
