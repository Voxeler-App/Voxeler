// Makes an alias of the Applications folder with an icon of our own. Usage: osascript -l JavaScript applications_link.js <icon.icns> <alias>
ObjC.import("AppKit");

function run([icon, alias]) {
    const fail = (what) => { throw new Error("cannot " + what); };
    const folder = $.NSURL.fileURLWithPathIsDirectory("/Applications", true);
    const bookmark = folder.bookmarkDataWithOptionsIncludingResourceValuesForKeysRelativeToURLError($.NSURLBookmarkCreationSuitableForBookmarkFile, $(), $(), null);
    if (bookmark.isNil()) fail("describe " + folder.path.js);
    if (!$.NSURL.writeBookmarkDataToURLOptionsError(bookmark, $.NSURL.fileURLWithPath(alias), 0, null)) fail("write " + alias);
    const image = $.NSImage.alloc.initWithContentsOfFile(icon);
    if (image.isNil()) fail("read " + icon);
    if (!$.NSWorkspace.sharedWorkspace.setIconForFileOptions(image, alias, 0)) fail("give an icon to " + alias);
}
