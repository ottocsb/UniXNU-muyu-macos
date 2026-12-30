// SPDX-License-Identifier: MIT
// UniXNU's scripts/macos-boot-shims/apfs_boot_util.c (why it exists is explained there) for a tablet without a keyboard: before the first
// start of the Data volume's services it also writes two settings, each only while its file does not exist. On locked boots also restore the keyboard for the locked account.
//  - the display and the system never sleep by themselves: waking the display asks for the password
//  - the Accessibility Keyboard is on (type 2: without dwelling, as UAVirtualKeyboardSetEnabled writes it; without it no window opens)
#include <CoreFoundation/CoreFoundation.h>
#include <copyfile.h>
#include <stdlib.h>
#include <dirent.h>
#include <fcntl.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef DATA
#define DATA "/System/Volumes/Data"
#endif
#define PLIST(body) "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" " \
	"\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n<plist version=\"1.0\"><dict>" body "</dict></plist>\n"

static void
write_new(const char *path, const char *text, uid_t uid, gid_t gid, mode_t mode)
{
	const int file = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, mode);
	const ssize_t size = (ssize_t)strlen(text);
	if (file < 0) {
		return;
	}
	const int ok = write(file, text, (size_t)size) == size && !fchown(file, uid, gid) && !fchmod(file, mode) && !fsync(file);
	close(file);
	fprintf(stderr, "apfs_boot_util (muyu): %s: %s\n", path, ok ? "written" : "failed");
}

// Read existing settings before cfprefsd starts. A missing or malformed file
// is never a reason to replace it or to change the login policy.
static CFMutableDictionaryRef
read_settings(int fd)
{
	struct stat st;
	if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > 1024 * 1024) {
		return NULL;
	}
	CFMutableDataRef data = CFDataCreateMutable(NULL, st.st_size);
	if (!data) return NULL;
	CFDataSetLength(data, st.st_size);
	CFPropertyListRef plist = NULL;
	if (pread(fd, CFDataGetMutableBytePtr(data), st.st_size, 0) == st.st_size) {
		plist = CFPropertyListCreateWithData(NULL, data, kCFPropertyListMutableContainers, NULL, NULL);
	}
	CFRelease(data);
	if (plist && CFGetTypeID(plist) != CFDictionaryGetTypeID()) {
		CFRelease(plist);
		return NULL;
	}
	return (CFMutableDictionaryRef)plist;
}

// A per-domain receipt keeps later changes made in System Settings intact.
static bool
prefer_chinese(CFMutableDictionaryRef prefs)
{
	CFStringRef key = CFSTR("AppleLanguages"), language = CFSTR("zh-Hans-CN");
	CFArrayRef old = CFDictionaryGetValue(prefs, key);
	if (old && CFGetTypeID(old) != CFArrayGetTypeID()) return false;
	CFMutableArrayRef list = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
	if (!list) return false;
	CFArrayAppendValue(list, language);
	for (CFIndex i = 0; old && i < CFArrayGetCount(old); ++i) {
		CFTypeRef item = CFArrayGetValueAtIndex(old, i);
		if (CFGetTypeID(item) != CFStringGetTypeID()) {
			CFRelease(list);
			return false;
		}
		if (!CFEqual(item, language)) CFArrayAppendValue(list, item);
	}
	CFDictionarySetValue(prefs, key, list);
	CFRelease(list);
	return true;
}

static void
update_preferences(int dir, uid_t uid, gid_t gid, bool language)
{
	const char *name = language ? ".GlobalPreferences.plist" : "com.apple.universalaccess.plist";
	const char *receipt = ".muyu-zh-Hans-v1";
	struct stat st, current;
	if (language && (!fstatat(dir, receipt, &current, AT_SYMLINK_NOFOLLOW) || errno != ENOENT)) return;
	int fd = openat(dir, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
	if (fd < 0 && (!language || errno != ENOENT)) return;
	CFMutableDictionaryRef prefs = NULL;
	CFDataRef data = NULL;
	if (fd >= 0) {
		if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_uid != uid || st.st_nlink != 1) goto out;
		prefs = read_settings(fd);
	} else {
		prefs = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	}
	if (!prefs) goto out;
	if (language) {
		if (!prefer_chinese(prefs)) goto out;
	} else {
		int keyboard = 2;
		CFNumberRef type = CFNumberCreate(NULL, kCFNumberIntType, &keyboard);
		if (!type) goto out;
		CFStringRef enabledKey = CFSTR("virtualKeyboardOnOff"), typeKey = CFSTR("AssistiveControlType");
		CFTypeRef oldType = CFDictionaryGetValue(prefs, typeKey);
		bool enabled = oldType && CFEqual(oldType, type) && CFDictionaryGetValue(prefs, enabledKey) == kCFBooleanTrue;
		if (!enabled) {
			CFDictionarySetValue(prefs, enabledKey, kCFBooleanTrue);
			CFDictionarySetValue(prefs, typeKey, type);
		}
		CFRelease(type);
		if (enabled) goto out;
	}
	data = CFPropertyListCreateData(NULL, prefs, kCFPropertyListBinaryFormat_v1_0, 0, NULL);
	if (!data) goto out;
	char tmp[64];
	snprintf(tmp, sizeof tmp, ".muyu-pref-%08x", arc4random());
	int dst = openat(dir, tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
	if (dst < 0) goto out;
	const CFIndex size = CFDataGetLength(data);
	mode_t mode = fd >= 0 ? st.st_mode & 0777 : (uid ? 0600 : 0644);
	int ok = write(dst, CFDataGetBytePtr(data), size) == size &&
	    (fd < 0 || !fcopyfile(fd, dst, NULL, COPYFILE_XATTR)) &&
	    !fchown(dst, uid, fd >= 0 ? st.st_gid : gid) && !fchmod(dst, mode) && !fsync(dst);
	if (close(dst)) ok = 0;
	if (ok && fd >= 0) {
		ok = !fstatat(dir, name, &current, AT_SYMLINK_NOFOLLOW) &&
		    current.st_dev == st.st_dev && current.st_ino == st.st_ino && !renameat(dir, tmp, dir, name);
	} else if (ok) {
		ok = !linkat(dir, tmp, dir, name, 0);
	}
	if (!ok || fd < 0) unlinkat(dir, tmp, 0);
	if (ok && language) {
		int mark = openat(dir, receipt, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
		if (mark >= 0) close(mark);
	}
out:
	if (data) CFRelease(data);
	if (prefs) CFRelease(prefs);
	if (fd >= 0) close(fd);
}

// Only the configured desktop account. The loginwindow policy stays read-only.
static void
desktop_preferences(void)
{
	int fd = open(DATA "/Library/Preferences/com.apple.loginwindow.plist", O_RDONLY | O_NOFOLLOW_ANY);
	if (fd < 0) return;
	CFMutableDictionaryRef login = read_settings(fd);
	close(fd);
	if (!login) return;
	CFTypeRef user = CFDictionaryGetValue(login, CFSTR("autoLoginUser"));
	char account[256], path[1024];
	if (user && CFGetTypeID(user) == CFStringGetTypeID() &&
	    CFStringGetCString(user, account, sizeof account, kCFStringEncodingUTF8) &&
	    account[0] && account[0] != '.' && !strchr(account, '/')) {
		snprintf(path, sizeof path, DATA "/Users/%s", account);
		int home = open(path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW_ANY);
		struct stat st;
		if (home >= 0 && !fstat(home, &st) && st.st_uid >= 501) {
			int dir = openat(home, "Library/Preferences", O_RDONLY | O_DIRECTORY | O_NOFOLLOW_ANY);
			if (dir >= 0) {
				update_preferences(dir, st.st_uid, st.st_gid, true);
				if (CFDictionaryGetValue(login, CFSTR("autoLoginUserScreenLocked")) == kCFBooleanTrue)
					update_preferences(dir, st.st_uid, st.st_gid, false);
				close(dir);
			}
		}
		if (home >= 0) close(home);
	}
	CFRelease(login);
}

int
main(int argc, char **argv)
{
	fprintf(stderr, "apfs_boot_util (muyu): phase %s: Data is mounted by the kernel; the read-only root container "
	    "has no other role volumes\n", argc > 1 ? argv[1] : "?");
	if (argc < 2 || strcmp(argv[1], "2")) {
		return 0;
	}
	write_new(DATA "/Library/Preferences/com.apple.PowerManagement.plist",
	    PLIST("<key>AC Power</key><dict><key>Display Sleep Timer</key><integer>0</integer>"
	    "<key>System Sleep Timer</key><integer>0</integer></dict>"), 0, 0, 0644);
	DIR *users = opendir(DATA "/Users");
	for (struct dirent *user; users && (user = readdir(users)); ) {
		char path[1200];
		struct stat home;
		snprintf(path, sizeof path, DATA "/Users/%s", user->d_name);
		if (user->d_name[0] == '.' || lstat(path, &home) || !S_ISDIR(home.st_mode) || home.st_uid < 501) {
			continue;
		}
		strlcat(path, "/Library/Preferences/com.apple.universalaccess.plist", sizeof path);
		write_new(path, PLIST("<key>AssistiveControlType</key><integer>2</integer><key>virtualKeyboardOnOff</key><true/>"), home.st_uid, home.st_gid, 0600);
	}
	if (users) {
		closedir(users);
	}
	int system = open(DATA "/Library/Preferences", O_RDONLY | O_DIRECTORY | O_NOFOLLOW_ANY);
	if (system >= 0) {
		update_preferences(system, 0, 0, true);
		close(system);
	}
	desktop_preferences();
	return 0;
}
