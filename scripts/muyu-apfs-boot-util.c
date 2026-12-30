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

static void
restore_keyboard(int dir, uid_t uid)
{
	const char *name = "com.apple.universalaccess.plist";
	int fd = openat(dir, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
	struct stat st, current;
	if (fd < 0) return;
	CFMutableDictionaryRef prefs = NULL;
	CFDataRef data = NULL;
	CFNumberRef type = NULL;
	if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_uid != uid || st.st_nlink != 1) goto out;
	prefs = read_settings(fd);
	if (!prefs) goto out;
	int keyboard = 2;
	type = CFNumberCreate(NULL, kCFNumberIntType, &keyboard);
	if (!type) goto out;
	CFStringRef enabledKey = CFSTR("virtualKeyboardOnOff"), typeKey = CFSTR("AssistiveControlType");
	CFTypeRef oldType = CFDictionaryGetValue(prefs, typeKey);
	if (oldType && CFEqual(oldType, type) && CFDictionaryGetValue(prefs, enabledKey) == kCFBooleanTrue) goto out;
	CFDictionarySetValue(prefs, enabledKey, kCFBooleanTrue);
	CFDictionarySetValue(prefs, typeKey, type);
	data = CFPropertyListCreateData(NULL, prefs, kCFPropertyListBinaryFormat_v1_0, 0, NULL);
	if (!data) goto out;

	// Keep the original until the complete new plist is durable.
	char tmp[64];
	snprintf(tmp, sizeof tmp, ".muyu-keyboard-%08x", arc4random());
	int dst = openat(dir, tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
	if (dst < 0) goto out;
	const CFIndex size = CFDataGetLength(data);
	int ok = write(dst, CFDataGetBytePtr(data), size) == size &&
	    !fcopyfile(fd, dst, NULL, COPYFILE_XATTR) && !fchown(dst, st.st_uid, st.st_gid) &&
	    !fchmod(dst, st.st_mode & 0777) && !fsync(dst);
	if (close(dst) || !ok || fstatat(dir, name, &current, AT_SYMLINK_NOFOLLOW) ||
	    current.st_dev != st.st_dev || current.st_ino != st.st_ino || renameat(dir, tmp, dir, name)) {
		unlinkat(dir, tmp, 0);
		fprintf(stderr, "muyu: keyboard preferences unchanged\n");
	} else {
		fprintf(stderr, "muyu: restored lock screen keyboard\n");
	}
out:
	if (data) CFRelease(data);
	if (type) CFRelease(type);
	if (prefs) CFRelease(prefs);
	close(fd);
}

// Limit the repair to the locked user's settings. The loginwindow file is read-only.
static void
locked_keyboard(void)
{
	int fd = open(DATA "/Library/Preferences/com.apple.loginwindow.plist", O_RDONLY | O_NOFOLLOW_ANY);
	if (fd < 0) return;
	CFMutableDictionaryRef login = read_settings(fd);
	close(fd);
	if (!login) return;
	CFTypeRef user = CFDictionaryGetValue(login, CFSTR("autoLoginUser"));
	char account[256], path[1024];
	if (CFDictionaryGetValue(login, CFSTR("autoLoginUserScreenLocked")) == kCFBooleanTrue &&
	    user && CFGetTypeID(user) == CFStringGetTypeID() &&
	    CFStringGetCString(user, account, sizeof account, kCFStringEncodingUTF8) &&
	    account[0] && account[0] != '.' && !strchr(account, '/')) {
		snprintf(path, sizeof path, DATA "/Users/%s", account);
		int home = open(path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW_ANY);
		struct stat st;
		if (home >= 0 && !fstat(home, &st) && st.st_uid >= 501) {
			int dir = openat(home, "Library/Preferences", O_RDONLY | O_DIRECTORY | O_NOFOLLOW_ANY);
			if (dir >= 0) {
				restore_keyboard(dir, st.st_uid);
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
	locked_keyboard();
	return 0;
}
