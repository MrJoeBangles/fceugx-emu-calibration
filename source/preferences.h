/****************************************************************************
 * FCE Ultra GX
 *
 * Daryl Borth 2008-2026
 *
 * preferences.h
 *
 * Preferences save/load to XML file
 ****************************************************************************/

// Asynchronous and silent: returns as soon as the settings are serialized and
// queued for the background writer.
bool SavePrefs();
// Lets any queued save finish, then saves right here. False if the settings could not be written.
bool SavePrefsAndWait();
// Where settings.xml was last read from or written to ("" before either): for telling the player
const char * PrefsFilePath();
// settings.xml held a Zapper sight calibration marked in use, but it could not be used (missing or damaged values),
// so the stock aim is in use
bool ZapperAimSavedButUnusable(int player);
void FixInvalidSettings();
void DefaultSettings();
void ApplySettings();
bool LoadPrefs();
void CreateMissingDirectories();
