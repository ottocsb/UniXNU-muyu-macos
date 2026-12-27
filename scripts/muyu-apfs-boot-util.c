// SPDX-License-Identifier: MIT
// UniXNU's scripts/macos-boot-shims/apfs_boot_util.c (why it exists is explained there) for a tablet without a keyboard: before the first
// start of the Data volume's services it also writes two settings, each only while its file does not exist. The user can change both.
//  - the display and the system never sleep by themselves: waking the display asks for the password
//  - the Accessibility Keyboard is on (type 2: without dwelling, as UAVirtualKeyboardSetEnabled writes it; without it no window opens)
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define DATA "/System/Volumes/Data"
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
	return 0;
}
