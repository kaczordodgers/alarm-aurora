/*
 * A driver without set_cqm_rssi_config, such as brcmfmac, answers the single
 * RSSI threshold of each connection with -EOPNOTSUPP, and netdev.c then polls
 * the signal. That answer can come after the connection has ended. The poll
 * must not run then: it reads netdev->handshake.
 *
 * This includes the real netdev.c and gives it the answers by hand.
 */
#include <assert.h>
#include <signal.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

#define wiphy_has_ext_feature test_has_ext_feature
#define wiphy_supports_cmds_auth_assoc test_is_softmac
#define wiphy_supports_firmware_roam test_firmware_roams
#define wiphy_get_extended_capabilities test_ext_capabilities
#define wiphy_get_rm_enabled_capabilities test_rm_capabilities
#define wiphy_radio_work_insert test_work_insert
#define wiphy_radio_work_done test_work_done
#define wiphy_radio_work_is_running test_work_is_running
#define l_genl_family_send test_family_send
#define l_genl_family_cancel test_family_cancel
#define l_timeout_create test_timeout_create
#define l_timeout_modify test_timeout_modify
#define l_timeout_remove test_timeout_remove
#define l_genl_msg_get_error test_msg_get_error
#define l_rtnl_set_linkmode_and_operstate test_set_operstate
#include "src/netdev.c"

static l_genl_msg_func_t cqm_cb;
static void *cqm_data;
static l_timeout_notify_cb_t poll_cb;
static void *poll_data;
static int polls, connected, failed, answer_err;

bool test_has_ext_feature(const struct wiphy *wiphy, uint32_t feature)
{
	return true;
}

bool test_is_softmac(struct wiphy *wiphy)
{
	return false;
}

bool test_firmware_roams(struct wiphy *wiphy)
{
	return true;
}

const uint8_t *test_ext_capabilities(struct wiphy *wiphy, uint32_t iftype)
{
	static const uint8_t none[] = { IE_TYPE_EXTENDED_CAPABILITIES, 0 };

	return none;
}

const uint8_t *test_rm_capabilities(struct wiphy *wiphy)
{
	return NULL;
}

uint32_t test_work_insert(struct wiphy *wiphy,
				struct wiphy_radio_work_item *item,
				int priority,
				const struct wiphy_radio_work_item_ops *ops)
{
	return item->id = 1;
}

void test_work_done(struct wiphy *wiphy, uint32_t id)
{
}

/* The radio is busy with a scan, so CMD_CONNECT has not been sent */
int test_work_is_running(struct wiphy *wiphy, uint32_t id)
{
	return 0;
}

unsigned int test_family_send(struct l_genl_family *family,
				struct l_genl_msg *msg,
				l_genl_msg_func_t callback, void *user_data,
				l_genl_destroy_func_t destroy)
{
	if (l_genl_msg_get_command(msg) == NL80211_CMD_SET_CQM) {
		cqm_cb = callback;
		cqm_data = user_data;
	}

	if (l_genl_msg_get_command(msg) == NL80211_CMD_GET_STATION)
		polls++;

	l_genl_msg_unref(msg);
	return 1;
}

bool test_family_cancel(struct l_genl_family *family, unsigned int id)
{
	return true;
}

struct l_timeout *test_timeout_create(unsigned int seconds,
				l_timeout_notify_cb_t callback, void *user_data,
				l_timeout_destroy_cb_t destroy)
{
	assert(callback == netdev_rssi_poll && !poll_cb);
	poll_cb = callback;
	poll_data = user_data;
	return (struct l_timeout *) &poll_cb;
}

void test_timeout_modify(struct l_timeout *timeout, unsigned int seconds)
{
}

void test_timeout_remove(struct l_timeout *timeout)
{
	poll_cb = NULL;
}

uint32_t test_set_operstate(struct l_netlink *rtnl, int ifindex,
				uint8_t linkmode, uint8_t operstate,
				l_netlink_command_func_t cb, void *user_data,
				l_netlink_destroy_func_t destroy)
{
	return 1;
}

static void second_passes(void)
{
	if (poll_cb)
		poll_cb((struct l_timeout *) &poll_cb, poll_data);
}

int test_msg_get_error(struct l_genl_msg *msg)
{
	return answer_err;
}

static void answer(int err)
{
	l_genl_msg_func_t cb = cqm_cb;

	assert(cb);
	cqm_cb = NULL;
	answer_err = err;
	cb(NULL, cqm_data);
}

static void connect_done(struct netdev *netdev, enum netdev_result result,
				void *event_data, void *user_data)
{
	if (result == NETDEV_RESULT_OK)
		connected++;
	else
		failed++;
}

static struct netdev *start(void)
{
	struct netdev *netdev = l_new(struct netdev, 1);
	struct scan_bss bss = { .addr = { 2, 0, 0, 0, 0, 1 },
				.frequency = 5180, .signal_strength = -5000 };

	netdev->type = NL80211_IFTYPE_STATION;
	netdev->ifi_flags = IFF_UP;
	/* An open network: netdev_connect() needs no key for it */
	assert(!netdev_connect(netdev, &bss, netdev_handshake_state_new(netdev),
				NULL, connect_done, NULL));
	assert(cqm_cb);
	return netdev;
}

static void answer_after_cancel(void)
{
	struct netdev *netdev = start();

	assert(!netdev_disconnect(netdev, NULL, NULL));
	assert(failed == 1 && !netdev->handshake);
	answer(-EOPNOTSUPP);
	second_passes();
	assert(!polls);
}

static void answer_after_link_loss(void)
{
	struct netdev *netdev = start();

	netdev_connect_ok(netdev);
	netdev_disconnected(netdev, NETDEV_RESULT_OK,
				NETDEV_EVENT_DISCONNECT_BY_AP, 0);
	answer(-EOPNOTSUPP);
	second_passes();
	assert(!polls);
}

static void next_connection_polls(void)
{
	struct netdev *netdev = start();

	netdev_disconnect(netdev, NULL, NULL);
	answer(-EOPNOTSUPP);
	netdev->work.id = 0;
	netdev->disconnect_cmd_id = 0;
	netdev->connected = false;
	l_free(netdev);

	netdev = start();
	answer(-EOPNOTSUPP);
	netdev_connect_ok(netdev);
	second_passes();
	assert(connected == 1 && polls == 1);
}

static void answer_before_connected(void)
{
	struct netdev *netdev = start();

	answer(-EOPNOTSUPP);
	netdev_connect_ok(netdev);
	second_passes();
	assert(connected == 1 && polls == 1);
}

static void answer_after_connected(void)
{
	struct netdev *netdev = start();

	netdev_connect_ok(netdev);
	answer(-EOPNOTSUPP);
	second_passes();
	assert(connected == 1 && polls == 1);
}

static void threshold_accepted(void)
{
	struct netdev *netdev = start();

	answer(0);
	netdev_connect_ok(netdev);
	second_passes();
	assert(connected == 1 && !polls);
}

static void disconnect_stops_poll(void)
{
	struct netdev *netdev = start();

	answer(-EOPNOTSUPP);
	netdev_connect_ok(netdev);
	assert(poll_cb);
	assert(!netdev_disconnect(netdev, NULL, NULL));
	assert(!poll_cb);
}

static const struct {
	const char *name;
	void (*run)(void);
} tests[] = {
	{ "answer after a cancelled join", answer_after_cancel },
	{ "answer after the link is lost", answer_after_link_loss },
	{ "the connection after that is polled", next_connection_polls },
	{ "answer before the connection is up", answer_before_connected },
	{ "answer after the connection is up", answer_after_connected },
	{ "threshold accepted, no poll", threshold_accepted },
	{ "a disconnect stops the poll", disconnect_stops_poll },
};

int main(void)
{
	unsigned int i;
	int result = 0;

	for (i = 0; i < L_ARRAY_SIZE(tests); i++) {
		int status;
		pid_t pid;

		fflush(NULL);
		pid = fork();
		assert(pid >= 0);

		if (!pid) {
			tests[i].run();
			_exit(0);
		}

		assert(waitpid(pid, &status, 0) == pid);

		if (WIFSIGNALED(status))
			printf("FAIL: %s: %s\n", tests[i].name,
						strsignal(WTERMSIG(status)));
		else if (status)
			printf("FAIL: %s\n", tests[i].name);
		else
			printf("PASS: %s\n", tests[i].name);

		result |= status;
	}

	return !!result;
}
