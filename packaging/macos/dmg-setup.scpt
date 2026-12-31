-- The disk image's window: its background, SurView.app on the left and
-- Applications on the right, the window's bars hidden. CPack's DragNDrop
-- generator runs it with the image mounted, its volume's name as the
-- argument, and keeps the .DS_Store Finder writes (CPACK_DMG_DS_STORE_SETUP_SCRIPT).
-- ParaView's ParaViewDMGSetup.scpt.in (paraview-superbuild,
-- projects/apple/files), with SurView's names: the same steps, the same
-- window and the same places. CPack copies dmg-background.tiff into the
-- image as .background/background.tiff.

on run argv
  set image_name to item 1 of argv

  tell application "Finder"
  tell disk image_name

    -- wait for the image to finish mounting
    set open_attempts to 0
    repeat while open_attempts < 4
      try
        open
          delay 1
          set open_attempts to 5
        close
      on error errStr number errorNumber
        set open_attempts to open_attempts + 1
        delay 10
      end try
    end repeat
    delay 5

    -- the first opening: icon view, the background and the icons' size
    open
      set current view of container window to icon view
      set theViewOptions to the icon view options of container window
      set background picture of theViewOptions to file ".background:background.tiff"
      set arrangement of theViewOptions to not arranged
      set icon size of theViewOptions to 128
      delay 5
    close

    -- the second: the window's size, its bars hidden, the two icons placed
    open
      update without registering applications
      tell container window
        set sidebar width to 0
        set statusbar visible to false
        set toolbar visible to false
        set the bounds to { 400, 100, 900, 465 }
        set position of item "SurView.app" to { 133, 200 }
        set position of item "Applications" to { 378, 200 }
      end tell
      update without registering applications
      delay 5
    close

    -- a last opening and closing, so Finder writes it all down
    open
      delay 5
    close

  end tell
  delay 1
end tell
end run
