# macOS bundle files

- `Info.plist.in` -- the Release `.app` bundle's Info.plist (CMakeLists.txt's APPLE block).
- `AppIcon.svg` -- the app icon's source: two panes (the editor's split view) over a
  keyboard, in the app's accent orange. An original design, no Korg name or logo.
- `AppIcon.icns` -- built from it, named by Info.plist's `CFBundleIconFile`:

```
# render AppIcon.svg at 1024x1024 with a transparent background (e.g. headless Chrome:
#   --default-background-color=00000000 --window-size=1024,1024 --screenshot)
mkdir AppIcon.iconset
for s in 16 32 128 256 512; do
  sips -z $s $s AppIcon-1024.png --out AppIcon.iconset/icon_${s}x${s}.png
  sips -z $((s*2)) $((s*2)) AppIcon-1024.png --out AppIcon.iconset/icon_${s}x${s}@2x.png
done
iconutil -c icns AppIcon.iconset -o AppIcon.icns
```

Only the Release build is a bundle; the Debug `build/kronos_editor` is a bare executable
and shows Finder's generic "exec" icon.
