/**
 * Marlin 3D Printer Firmware
 * Copyright (c) 2020 MarlinFirmware [https://github.com/MarlinFirmware/Marlin]
 *
 * Based on Sprinter and grbl.
 * Copyright (c) 2011 Camiel Gubbels / Erik van der Zalm
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 */

#include "../gcode.h"
#include "../../module/settings.h"
#include "../../inc/MarlinConfig.h"

#if ENABLED(CONFIGURATION_EMBEDDING)
  #include "../../sd/cardreader.h"
  #include "../../mczip.h"
#endif

/**
 * M500: Store settings in EEPROM
 */

#if ENABLED(SETTINGS_SD_BACKUP)

  #include "../../sd/cardreader.h"
  #include "../../lcd/marlinui.h"

  #ifndef SETTINGS_BACKUP_FILE
    #define SETTINGS_BACKUP_FILE "SETTINGS.GCO"   // Restore by printing it from SD
  #endif
  #ifndef SETTINGS_BACKUP_PREV
    #define SETTINGS_BACKUP_PREV "SETTPREV.GCO"   // The backup before that
  #endif

  /**
   * Capture "M503 S0" (settings for replay) into a G-code file in the SD root,
   * using the serial runtime hook. Mesh lines (G29 W) are left out because a
   * stored mesh goes stale across firmware/grid changes. The file ends with
   * M500, so printing it restores and saves the settings.
   */
  namespace SettingsBackup {
    static MediaFile out;
    static char line[100];
    static uint8_t len;
    static bool overflow;

    static void flush_line() {
      line[len] = '\0';
      char *p = line;
      if (strncmp_P(p, PSTR("echo:"), 5) == 0) p += 5;
      while (*p == ' ') ++p;
      if (*p && !overflow && strncmp_P(p, PSTR("G29 W"), 5) != 0) {
        out.write(p, strlen(p));
        out.write("\r\n", 2);
      }
      len = 0; overflow = false;
    }

    static void hook(void*, uint8_t c) {
      if (c == '\r') return;
      if (c == '\n') { flush_line(); return; }
      if (len < sizeof(line) - 1) line[len++] = c; else overflow = true;
    }
  }

  bool settings_backup_to_sd(const bool automatic) {
    using namespace SettingsBackup;
    if (!card.isMounted()) {
      if (!automatic) { SERIAL_ECHOLNPGM("Settings backup: no SD card"); ui.set_status(F("Backup: no SD card")); }
      return false;
    }
    if (card.isFileOpen()) {   // Printing from SD (maybe the backup itself): don't touch files
      SERIAL_ECHOLNPGM("Settings backup: skipped while an SD file is open");
      if (!automatic) ui.set_status(F("Backup: SD busy"));
      return false;
    }

    // Keep one previous copy: SETTINGS.GCO -> SETTPREV.GCO
    { MediaFile root = card.getroot(); MediaFile::remove(&root, SETTINGS_BACKUP_PREV); }
    {
      MediaFile root = card.getroot(), old;
      if (old.open(&root, SETTINGS_BACKUP_FILE, O_READ)) {
        MediaFile root2 = card.getroot();
        old.rename(&root2, SETTINGS_BACKUP_PREV);
        old.close();
      }
    }

    MediaFile root = card.getroot();
    if (!out.open(&root, SETTINGS_BACKUP_FILE, O_CREAT | O_WRITE | O_TRUNC)) {
      SERIAL_ECHOLNPGM("Settings backup: can't create " SETTINGS_BACKUP_FILE);
      ui.set_status(F("Backup failed"));
      return false;
    }
    static const char header[] PROGMEM =
      "; Marlin settings backup (M505). Print this file from SD to restore.\r\n"
      "; Ends with M500 (save). Edit lines here before restoring if limits changed.\r\n";
    char buf[sizeof(header)];
    strcpy_P(buf, header);
    out.write(buf, strlen(buf));

    len = 0; overflow = false;
    MYSERIAL1.setHook(hook, nullptr, nullptr);
    settings.report(true);                // Same as M503 S0
    MYSERIAL1.setHook();
    if (len) flush_line();

    out.write("M500\r\nM117 Settings restored\r\n", 30);
    out.close();

    SERIAL_ECHOLNPGM("Settings backed up to " SETTINGS_BACKUP_FILE);
    ui.set_status(F("Settings saved to SD"));
    return true;
  }

  /**
   * M505: Back up settings to SETTINGS.GCO on the SD card
   */
  void GcodeSuite::M505() { (void)settings_backup_to_sd(false); }

#endif // SETTINGS_SD_BACKUP

void GcodeSuite::M500() {
  const bool good = settings.save();
  #if ALL(SETTINGS_SD_BACKUP, SETTINGS_SD_BACKUP_ON_SAVE)
    if (good) (void)settings_backup_to_sd(true);
  #else
    UNUSED(good);
  #endif
}

/**
 * M501: Read settings from EEPROM
 */
void GcodeSuite::M501() {
  (void)settings.load();
}

/**
 * M502: Revert to default settings
 */
void GcodeSuite::M502() {
  (void)settings.reset();
}

#if DISABLED(DISABLE_M503)

  /**
   * M503: print settings currently in memory
   *
   *   S<bool> : Include / exclude header comments in the output. (Default: S1)
   *
   * With CONFIGURATION_EMBEDDING:
   *   C<flag> : Save the full Marlin configuration to SD Card as "mc.zip"
   */
  void GcodeSuite::M503() {
    (void)settings.report(!parser.boolval('S', true));

    #if ENABLED(CONFIGURATION_EMBEDDING)
      if (parser.seen_test('C')) {
        MediaFile file;
        // Need to create the config size on the SD card
        MediaFile root = card.getroot();
        if (file.open(&root, "mc.zip", O_WRITE|O_CREAT)) {
          bool success = true;
          for (uint16_t i = 0; success && i < sizeof(mc_zip); ++i) {
            const uint8_t c = pgm_read_byte(&mc_zip[i]);
            success = (file.write(c) == 1);
          }
          success = file.close() && success;

          if (success) SERIAL_ECHO_MSG("Configuration saved as 'mc.zip'");
        }
      }
    #endif
  }

#endif // !DISABLE_M503

#if ENABLED(EEPROM_SETTINGS)

  #if ENABLED(MARLIN_DEV_MODE)
    #include "../../libs/hex_print.h"
  #endif

  /**
   * M504: Validate EEPROM Contents
   */
  void GcodeSuite::M504() {
    #if ENABLED(MARLIN_DEV_MODE)
      const bool dowrite = parser.seenval('W');
      if (dowrite || parser.seenval('R')) {
        uint8_t val = 0;
        int addr = parser.value_ushort();
        if (dowrite) {
          val = parser.byteval('V');
          persistentStore.write_data(addr, &val);
          SERIAL_ECHOLNPGM("Wrote address ", addr, " with ", val);
        }
        else {
          if (parser.seenval('T')) {
            const int endaddr = parser.value_ushort();
            while (addr <= endaddr) {
              persistentStore.read_data(addr, &val);
              SERIAL_ECHOLNPGM("0x", hex_word(addr), ":", hex_byte(val));
              addr++;
              safe_delay(10);
            }
            SERIAL_EOL();
          }
          else {
            persistentStore.read_data(addr, &val);
            SERIAL_ECHOLNPGM("Read address ", addr, " and got ", val);
          }
        }
        return;
      }
    #endif

    if (settings.validate())
      SERIAL_ECHO_MSG("EEPROM OK");
  }

#endif
