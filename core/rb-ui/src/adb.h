/* adb.h: live adb state and the few adb actions RobustBoot offers.
 * Device-independent: it reads /proc, /sys and Android properties only.
 * It lives in rb-ui until rbd exists; then it moves there and rb-ui asks rbd instead. */
#ifndef RB_ADB_H
#define RB_ADB_H
#include <stdbool.h>
#include <stdint.h>

#define RB_ADB_MAX_PEERS 16
#define RB_ADB_MAX_BLOCKED 8

typedef struct {
    char addr[64];          /* printable remote address, e.g. 192.168.1.20 */
    int port;               /* remote port */
    bool v6;                /* found in /proc/net/tcp6 (address may be v4-mapped) */
    uint32_t local[4], remote[4];   /* raw addresses, network byte order, for SOCK_DESTROY */
    uint16_t lport, rport;          /* host byte order */
} rb_adb_peer;

typedef struct {
    bool usb_cable;         /* USB controller is configured by a computer */
    bool usb_adb;           /* sys.usb.config contains adb */
    int tcp_port;           /* port adbd listens on; 0 = wireless adb off */
    bool secure;            /* ro.adb.secure=1: computers need an authorized key */
    char wifi_ip[64];       /* "" = Wi-Fi not connected */
    int npeers;
    rb_adb_peer peers[RB_ADB_MAX_PEERS];
    int nblocked;                       /* addresses whose connections are cut on sight */
    char blocked[RB_ADB_MAX_BLOCKED][64];
} rb_adb_state;

int rb_adb_read(rb_adb_state *s);                 /* live, from the phone; 0 on success */
void rb_adb_from_model(rb_adb_state *s);          /* previews: the same state, from the model */
bool rb_adb_same(const rb_adb_state *a, const rb_adb_state *b);

int rb_adb_ensure_usb(void);                      /* USB adb is the default: switch it on if it is off */
int rb_adb_set_wireless(int port);                /* 0 = off; restarts adbd (USB reconnects by itself) */
int rb_adb_disconnect(const rb_adb_peer *p);      /* close one network connection (TCP reset) */

/* adb clients redial a network device by themselves, so a disconnect alone does not last. Blocking an
 * address adds a firewall rule (iptables from rb-tools, chain rb_adb) that refuses its new connections on the
 * adb port, and cuts the ones it already has. Allow removes the rule; switching wireless off clears all.
 * Without iptables, blocked connections are still cut whenever rb_adb_read() sees them, but a client that
 * redials fast can slip a command in between two looks. */
void rb_adb_guard(bool on);                    /* adb's port closed to programs on the phone itself */
void rb_adb_block(const char *addr);
void rb_adb_allow(const char *addr);

#endif
