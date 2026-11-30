/* WP210 iOS port: everything under /var/mobile/Library/sweetssh */
#define SWEET_DIR "/var/mobile/Library/sweetssh"
#define SWEET_SHELL SWEET_DIR "/bin/sh"
#define SWEET_PASSWORD "alpine"
#define DSS_PRIV_FILENAME SWEET_DIR "/etc/dropbear_dss_host_key"
#define RSA_PRIV_FILENAME SWEET_DIR "/etc/dropbear_rsa_host_key"
#define ECDSA_PRIV_FILENAME SWEET_DIR "/etc/dropbear_ecdsa_host_key"
#define ED25519_PRIV_FILENAME SWEET_DIR "/etc/dropbear_ed25519_host_key"
#define DEFAULT_PATH SWEET_DIR "/bin:/usr/bin:/bin:/usr/sbin:/sbin"
#define DEFAULT_ROOT_PATH SWEET_DIR "/bin:/usr/sbin:/usr/bin:/sbin:/bin"
#define SFTPSERVER_PATH SWEET_DIR "/bin/sftp-server"
#define DROPBEAR_PATH_SSH_PROGRAM SWEET_DIR "/bin/dbclient"
#define DROPBEAR_X11FWD 0
#define DROPBEAR_SVR_AGENTFWD 0
#define DROPBEAR_CLI_AGENTFWD 0
#define DO_MOTD 0
/* iOS has no setresgid(); only root logs in here anyway */
#define DROPBEAR_SVR_DROP_PRIVS 0
#define DROPBEAR_SVR_LOCALSTREAMFWD 0
