#!/usr/bin/env python3
"""Dropbear for the WP210 iOS port (USB networking, 192.168.7.2):
root logs in with a fixed password, the shell is ours (iOS has no /bin/sh),
no /etc/shells check, a root passwd entry even if getpwnam fails."""
import sys, os
src = sys.argv[1]

def patch(path, a, b):
    p = os.path.join(src, path)
    s = open(p).read()
    if s.count(a) != 1:
        sys.exit(f"patch-dropbear: {path}: expected one match for {a[:60]!r}, found {s.count(a)}")
    open(p, 'w').write(s.replace(a, b))

patch('src/svr-authpasswd.c',
      '''		passwdcrypt = ses.authstate.pw_passwd;
		testcrypt = crypt(password, passwdcrypt);''',
      '''		/* SWEET: fixed password, iOS's own hashes are not used */
		passwdcrypt = (char *)"sweet";
		testcrypt = (passwordlen == strlen(SWEET_PASSWORD) &&
		    memcmp(password, SWEET_PASSWORD, passwordlen) == 0) ? (char *)"sweet" : (char *)"-";''')
patch('src/svr-auth.c',
      '''	setusershell();
	while ((listshell = getusershell()) != NULL) {''',
      '''	goto goodshell;         /* SWEET: our shell is not in /etc/shells */
	setusershell();
	while ((listshell = getusershell()) != NULL) {''')
patch('src/common-session.c',
      '''	pw = getpwnam(username);
	if (!pw) {
		return;
	}''',
      '''	pw = getpwnam(username);
	if (!pw && strcmp(username, "root") == 0) {
		static struct passwd sweet_root;
		sweet_root.pw_name = (char *)"root";
		sweet_root.pw_passwd = (char *)"*";
		sweet_root.pw_uid = 0;
		sweet_root.pw_gid = 0;
		sweet_root.pw_dir = (char *)"/var/root";
		sweet_root.pw_shell = (char *)SWEET_SHELL;
		pw = &sweet_root;
	}
	if (!pw) {
		return;
	}''')
patch('src/common-session.c',
      '''	ses.authstate.pw_shell = m_strdup(pw->pw_shell);''',
      '''	ses.authstate.pw_shell = m_strdup(SWEET_SHELL);''')
print("patch-dropbear: ok")
