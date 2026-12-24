disctwo  /  CARD2 for PlayStation 2

CARD2 backs up and writes PS1 memory cards on a PS2. It makes a verified
backup before every write and reads back everything it writes. It works on
the 1,024 physical frames of the card in slot 2 and does not open the PS1
save directory. It cannot write PS2 cards or select slot 1. Use a PS1
card and a controller in port 1, without a multitap. A card that holds only
64 KiB works too, but only for disctwo lite, whose halves are the same.

AUTOMATIC READ-ONLY CHECK

To diagnose a card without controller input, copy CHECK2.ELF alone to USB.
Launch it in wLaunchELF with slot 2 empty, then insert the PS1 card when
prompted. It automatically reads all 1024 frames twice. It does not use
USB after launch, and its slot 2 driver rejects write requests.

Photograph the result or the error including frame, SIO2 and reply codes.
If both reads agree, compare the displayed CRC32 with the disctwo CRC32.
Identical 64 KiB halves suggest mirrored storage but do not prove it.
Power off at the result screen before removing the card.

CARD2 - BACKUP ONLY

1. Copy CARD2.ELF and WRITE.MCD to the root of a FAT32 USB drive. Connect
   just this USB drive. Leave slot 2 empty while starting the PS2.
2. In wLaunchELF open mass:/CARD2.ELF. Leave Free McBoot in slot 1.
   Wait for the utility menu before inserting the PS1 card in slot 2.
   CARD2 checks mass:/WRITE.MCD before accessing the card. The menu
   shows its CRC32 or the USB error. SELECT retries the USB check.
   X can still back up the card if the drive mounts without an image.
   The bottom line shows controller status and a rotating indicator.
   If the pad is disconnected or waiting, try CHECK2.ELF instead.
3. Press X. It reads the card twice, saves a new DT000/BACKUP.MCD (then
   DT001, etc.) and compares the file with the card contents. Wait for
   "Backup verified". Note the path and CRC32 shown on the screen.
4. Power off, remove the PS1 card and copy that folder to your computer.
   Keep your original backup. It should be exactly 131072 bytes. On macOS
   you can check the CRC with "crc32 /path/to/BACKUP.MCD" if installed.

WRITE OR RESTORE - REPLACES THE WHOLE PS1 CARD

Repeat steps 1 and 2. WRITE.MCD holds the image that was
chosen when this folder was built. For another console, copy a raw 128 KiB
MCD file with a valid MC header to the USB root as WRITE.MCD. To restore
a backup, use a COPY of its BACKUP.MCD as WRITE.MCD.

Press Square. The utility makes a fresh verified backup, then shows the
old and new CRC32 values. Circle cancels. Only if the target and CRC are
correct, hold L1 + R1 + START together for two seconds. Keep both cards
and USB connected and do not reset or switch off during the operation.
The utility rechecks the files and card, writes changed frames and
reads back the entire card. Allow a few minutes. Wait for "Done. All
1024 frames verified." Triangle on the menu is a read-only comparison.

On error, note the message, frame and codes. Keep every backup. A failed
write can leave the card incomplete. Do not boot a partially written card.
A 64 KiB mirrored card can only store an image whose halves are identical,
as disctwo's are. For any other image, detection requires a first
write after confirmation. If both addresses changed, CARD2 attempts to
undo the change and compares all 1024 frames with the original data.
"Undo verified" means the card matches this backup and the requested
image was not installed. Do not retry a full-size image on that card.

After completion power off before removing the PS1 card. If it holds
disctwo, keep it out of the PS2 browser and other memory card managers.
On the PS1 insert it into slot 2, turn on with
the lid open, and select Memory Card.

Built with PS2SDK (c) PS2DEV contributors, Academic Free License 2.0.
Source and notices: https://github.com/ps2dev/ps2sdk and PS2SDK.TXT.
Program source in tools/ps2. See LICENSE.TXT for disctwo and card notices.
