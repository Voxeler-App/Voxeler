"""Writes packaging/disk/DS_Store, which tells Finder how to show the disk image. Only needed after moving something in the window.

Usage: disk_layout.py <mounted Voxeler image> <DS_Store>, with ds_store 1.3.2 and mac_alias 2.2.3 from PyPI.
"""

import sys
from pathlib import Path

from ds_store import DSStore
from mac_alias import Alias

WINDOW = "{{200, 200}, {660, 392}}"  # the title bar is part of it
PLACES = {"Voxeler.app": (170, 170), "Applications": (490, 170)}


def write_layout(volume: Path, store: Path) -> None:
    background = Alias.for_file(str(volume / ".background" / "background.tiff"))
    with DSStore.open(str(store), "w+") as layout:
        layout["."]["vSrn"] = ("long", 1)
        layout["."]["icvl"] = ("type", b"icnv")
        layout["."]["bwsp"] = {
            "WindowBounds": WINDOW, "SidebarWidth": 0, "ShowSidebar": False, "ContainerShowSidebar": False, "ShowToolbar": False,
            "ShowTabView": False, "ShowStatusBar": False, "ShowPathbar": False, "PreviewPaneVisibility": False,
        }
        # No bookmark (pBBk) of the background: Finder would trust it over the alias, and it only fits the image it was made on.
        layout["."]["icvp"] = {
            "viewOptionsVersion": 1, "backgroundType": 2, "backgroundImageAlias": background.to_bytes(), "backgroundColorRed": 1.0,
            "backgroundColorGreen": 1.0, "backgroundColorBlue": 1.0, "iconSize": 128.0, "textSize": 13.0, "labelOnBottom": True, "arrangeBy": "none",
            "gridOffsetX": 0.0, "gridOffsetY": 0.0, "gridSpacing": 100.0, "showIconPreview": True, "showItemInfo": False,
            "scrollPositionX": 0.0, "scrollPositionY": 0.0,
        }
        for name, place in PLACES.items():
            layout[name]["Iloc"] = place


if __name__ == "__main__":
    write_layout(Path(sys.argv[1]), Path(sys.argv[2]))
