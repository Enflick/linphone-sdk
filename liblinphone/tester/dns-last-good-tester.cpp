/*
 * Copyright (c) 2010-2026 Belledonne Communications SARL.
 *
 * This file is part of Liblinphone
 * (see https://gitlab.linphone.org/BC/public/liblinphone).
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Affero General Public License as
 * published by the Free Software Foundation, either version 3 of the
 * License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Affero General Public License for more details.
 *
 * You should have received a copy of the GNU Affero General Public License
 * along with this program. If not, see <http://www.gnu.org/licenses/>.
 */

/*
 * The [net] dns_last_good_* keys: when the lookup of the SIP or TURN host fails, the last good address is used.
 * The tested core asks a scripted DNS server, and connects to the flexisip and TURN servers of the test platform, which
 * must listen on 127.0.0.1.
 */

#include <atomic>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "bctoolbox/port.h"
#include "bctoolbox/vconnect.h"
#include "mediastreamer2/ice.h"

#include "call/call.h"
#include "conference/session/media-session.h"
#include "conference/session/streams.h"
#include "fake_dns_server.h"
#include "liblinphone_tester.h"
#include "nat/nat-policy.h"
#include "sal/sal.h"
#include "shared_tester_functions.h"
#include "tester_utils.h"

using namespace std;
using LinphonePrivate::NatPolicy;

/* BC_ASSERT_STRING_EQUAL for std::string, temporary ones included */
#define ASSERT_STRING_IS(actual, expected)                                                                             \
	do {                                                                                                               \
		string actualString = (actual), expectedString = (expected);                                                   \
		BC_ASSERT_STRING_EQUAL(actualString.c_str(), expectedString.c_str());                                          \
	} while (0)

namespace {

constexpr const char *sipHost = "sip.example.org";
constexpr const char *turnHost = "stun.example.org";
constexpr const char *turnSrvHost = "turn.example.org"; // it has only an SRV record, whose target is turnHost
constexpr const char *turnSrv = "_turn._udp.turn.example.org";
constexpr const char *tlsUri = "sip:sip.example.org:5061;transport=tls";
constexpr const char *lastGoodLog = "DNS last good fallback: ";

/* Keeps the logs of a library, belle-sip by default, because they tell which addresses a channel tries, and when. */
class LogCapture {
public:
	struct Line {
		uint64_t time;
		BctbxLogLevel level;
		string text;
	};

	explicit LogCapture(const char *domain = "belle-sip") : mDomain(domain) {
		mLevelMask = bctbx_get_log_level_mask(mDomain);
		bctbx_set_log_level(mDomain, BCTBX_LOG_MESSAGE);
		mHandler = bctbx_create_log_handler(onLog, [](bctbx_log_handler_t *handler) { bctbx_free(handler); }, this);
		bctbx_add_log_handler(mHandler);
	}
	~LogCapture() {
		bctbx_remove_log_handler(mHandler);
		bctbx_set_log_level_mask(mDomain, (int)mLevelMask);
	}
	void clear() {
		lock_guard<mutex> lock(mMutex);
		mLines.clear();
	}
	vector<Line> find(const string &text) {
		lock_guard<mutex> lock(mMutex);
		vector<Line> found;
		for (const auto &line : mLines) {
			if (line.text.find(text) != string::npos) found.push_back(line);
		}
		return found;
	}

private:
	static void onLog(void *info, const char *domain, BctbxLogLevel level, const char *format, va_list args) {
		auto self = static_cast<LogCapture *>(info);
		if (!domain || strcmp(domain, self->mDomain) != 0) return;
		char text[512];
		vsnprintf(text, sizeof(text), format, args);
		lock_guard<mutex> lock(self->mMutex);
		self->mLines.push_back({bctbx_get_cur_time_ms(), level, text});
	}

	const char *mDomain;
	bctbx_log_handler_t *mHandler;
	unsigned int mLevelMask;
	mutex mMutex;
	vector<Line> mLines;
};

/* Listens on another loopback address, and forwards each connection to a port of 127.0.0.1. Check isListening(): some
 * systems, macOS for example, have only 127.0.0.1 by default. */
class TcpForwarder {
public:
	TcpForwarder(const char *address, int port, int targetPort) : mTargetPort(targetPort) {
		int reuse = 1;
		struct sockaddr_in addr = makeAddress(address, port);
		mListener = bctbx_socket(AF_INET, SOCK_STREAM, 0);
		bctbx_setsockopt(mListener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
		if (bctbx_bind(mListener, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(mListener, 5) != 0) {
			ms_error("Can't listen on %s:%i", address, port);
			return;
		}
		mThread = thread([this] { run(); });
	}
	~TcpForwarder() {
		mRunning = false;
		if (mThread.joinable()) mThread.join();
		for (const auto &link : mLinks) {
			bctbx_socket_close(link.first);
			bctbx_socket_close(link.second);
		}
		bctbx_socket_close(mListener);
	}
	bool isListening() const {
		return mThread.joinable();
	}
	int getConnectionCount() const {
		return mConnectionCount;
	}

private:
	static struct sockaddr_in makeAddress(const char *address, int port) {
		struct sockaddr_in addr = {};
		addr.sin_family = AF_INET;
		addr.sin_port = htons((uint16_t)port);
		inet_pton(AF_INET, address, &addr.sin_addr);
		return addr;
	}
	static bool forward(bctbx_socket_t from, bctbx_socket_t to) {
		char buffer[4096];
		ssize_t size = bctbx_recv(from, buffer, sizeof(buffer), 0);
		return size > 0 && bctbx_send(to, buffer, (size_t)size, 0) == size;
	}
	void run() {
		while (mRunning) {
			struct timeval timeout = {0, 10000};
			bctbx_socket_t highest = mListener;
			fd_set set;
			FD_ZERO(&set);
			FD_SET(mListener, &set);
			for (const auto &link : mLinks) {
				FD_SET(link.first, &set);
				FD_SET(link.second, &set);
				highest = max(highest, max(link.first, link.second));
			}
			if (select((int)highest + 1, &set, nullptr, nullptr, &timeout) <= 0) continue;
			for (auto it = mLinks.begin(); it != mLinks.end();) {
				if ((FD_ISSET(it->first, &set) && !forward(it->first, it->second)) ||
				    (FD_ISSET(it->second, &set) && !forward(it->second, it->first))) {
					bctbx_socket_close(it->first);
					bctbx_socket_close(it->second);
					it = mLinks.erase(it);
				} else ++it;
			}
			if (FD_ISSET(mListener, &set)) {
				struct sockaddr_in target = makeAddress("127.0.0.1", mTargetPort);
				bctbx_socket_t client = accept(mListener, nullptr, nullptr);
				bctbx_socket_t server = bctbx_socket(AF_INET, SOCK_STREAM, 0);
				if (bctbx_connect(server, (struct sockaddr *)&target, sizeof(target)) != 0) {
					ms_error("Can't connect to port %i", mTargetPort);
				}
				mLinks.emplace_back(client, server);
				++mConnectionCount;
			}
		}
	}

	int mTargetPort;
	bctbx_socket_t mListener;
	vector<pair<bctbx_socket_t, bctbx_socket_t>> mLinks; // used only by the thread while it runs
	atomic<int> mConnectionCount{0};
	atomic<bool> mRunning{true};
	thread mThread;
};

/* What a test needs, and a core configured like an app does it: with the keys in the config that creates the core. */
class LastGoodTest {
public:
	struct Settings {
		string proxy = tlsUri;
		bool fallback = true;
		int maxAge = 86400;
		int waitMs = 3000;
		bool ipv6 = false;
	};

	LastGoodTest() {
		mDns = fake_dns_server_new();
		linphone_factory_set_data_dir(linphone_factory_get(), bc_tester_get_writable_dir_prefix());
		mFile = string(bc_tester_get_writable_dir_prefix()) + "/dns-last-good.txt";
		remove(mFile.c_str());
	}
	~LastGoodTest() {
		stopCore();
		fake_dns_server_destroy(mDns);
		remove(mFile.c_str());
	}

	void startCore(const Settings &settings) {
		ostringstream text;
		text << "[sip]\nsip_port=-1\nsip_tcp_port=-1\nsip_tls_port=-1\ndefault_proxy=0\nping_with_options=0\n"
		     << "[auth_info_0]\nusername=marie\npasswd=secret\nrealm=sip.example.org\n"
		     << "[proxy_0]\nreg_proxy=<" << settings.proxy << ">\nreg_route=<" << settings.proxy << ">\n"
		     << "reg_identity=sip:marie@sip.example.org\nreg_expires=120\nreg_sendregister=1\npublish=0\n"
		     << "[rtp]\naudio_rtp_port=-1--1\nvideo_rtp_port=-1--1\ntext_rtp_port=-1--1\n"
		     << "[video]\ncapture=0\ndisplay=0\n[sound]\nechocancellation=0\n"
		     << "[storage]\nuri=null\ncall_logs_db_uri=null\nfriends_db_uri=null\n"
		     /* the same device in each test, so that the server never has several contacts for this user */
		     << "[misc]\nuuid=5e8b1d3c-6c1f-4b7e-9d3a-2f0c1a7b9e10\nauto_iterate=0\n";
		if (settings.fallback) {
			text << "[net]\ndns_last_good_fallback=1\ndns_last_good_max_age=" << settings.maxAge
			     << "\ndns_last_good_wait_ms=" << settings.waitMs << "\n";
		}
		LinphoneConfig *config = linphone_config_new_from_buffer(text.str().c_str());
		LinphoneCoreCbs *cbs = linphone_factory_create_core_cbs(linphone_factory_get());
		linphone_core_cbs_set_user_data(cbs, this);
		linphone_core_cbs_set_registration_state_changed(cbs, onRegistrationStateChanged);
		mCore = configure_lc_from(cbs, bc_tester_get_resource_dir_prefix(), config, nullptr);
		linphone_core_cbs_unref(cbs);
		linphone_config_unref(config);

		/* Ask the scripted DNS server only: the hosts file of the tester would hide it. */
		bctbx_list_t *servers = bctbx_list_append(nullptr, (void *)fake_dns_server_get_address(mDns));
		belle_sip_stack_set_dns_user_hosts_file(
		    static_cast<belle_sip_stack_t *>(linphone_core_get_sal(mCore)->getStackImpl()), nullptr);
		linphone_core_set_dns_servers(mCore, servers);
		bctbx_list_free(servers);
		linphone_core_enable_ipv6(mCore, settings.ipv6);

		/* The certificate of the server and its name are checked, whatever the address is. */
		BC_ASSERT_TRUE(linphone_core_is_verify_server_certificates(mCore));
		BC_ASSERT_TRUE(linphone_core_is_verify_server_cn(mCore));
		mRegistered = mFailed = 0;
		linphone_core_start(mCore);
	}
	void stopCore() {
		if (!mCore) return;
		linphone_core_stop(mCore);
		linphone_core_unref(mCore);
		mCore = nullptr;
	}

	bool waitUntil(const function<bool()> &condition, int timeoutMs) {
		uint64_t end = bctbx_get_cur_time_ms() + (uint64_t)timeoutMs;
		while (!condition()) {
			if (bctbx_get_cur_time_ms() > end) return false;
			linphone_core_iterate(mCore);
			if (mOther) linphone_core_iterate(mOther);
			ms_usleep(5000);
		}
		return true;
	}
	void wait(int ms) {
		waitUntil([] { return false; }, ms);
	}
	/* Waits for the result of a registration that starts now. */
	bool registers(const function<void()> &start, int timeoutMs = 20000) {
		mRegistered = mFailed = 0;
		start();
		waitUntil([this] { return mRegistered + mFailed > 0; }, timeoutMs);
		return mRegistered == 1 && mFailed == 0;
	}
	/* The network goes away and comes back, so the core needs a new connection. */
	bool registersOnNewConnection() {
		linphone_core_set_network_reachable(mCore, FALSE);
		wait(200);
		mLogs.clear();
		return registers([this] { linphone_core_set_network_reachable(mCore, TRUE); });
	}
	bool refreshesRegistration() {
		mLogs.clear();
		return registers([this] { linphone_core_refresh_registers(mCore); });
	}

	void answerDns(const char *host, const char *addresses, int ttl) {
		fake_dns_server_answer(mDns, host, FakeDnsA, ttl, addresses);
		fake_dns_server_fail(mDns, host, FakeDnsAAAA, FakeDnsEmpty);
	}
	void failDns(const char *host, fake_dns_failure_t failure) {
		fake_dns_server_fail(mDns, host, FakeDnsA, failure);
		fake_dns_server_fail(mDns, host, FakeDnsAAAA, failure);
		fake_dns_server_fail(mDns, (string("_sips._tcp.") + host).c_str(), FakeDnsSRV, failure);
		fake_dns_server_fail(mDns, (string("_turn._udp.") + host).c_str(), FakeDnsSRV, failure);
	}

	/* The address list that the file has for a host, and the time when it was confirmed. Empty if there is none. */
	string savedAddresses(const string &host, time_t *confirmed = nullptr) const {
		ifstream file(mFile);
		string line;
		while (getline(file, line)) {
			istringstream fields(line);
			string name, addresses;
			long long time = 0;
			fields >> name >> time >> addresses;
			if (name == host) {
				if (confirmed) *confirmed = (time_t)time;
				return addresses;
			}
		}
		return "";
	}
	void writeFile(const string &addresses, time_t confirmed, const char *host = sipHost) const {
		ofstream file(mFile);
		file << "belle-sip-dns-last-good 1\n" << host << " " << (long long)confirmed << " " << addresses << "\n";
	}

	/* The remembered address was used once, for this host and this reason. Returns its age, or -1. */
	int checkLastGoodUsed(const char *host, const char *reason) {
		auto lines = mLogs.find(lastGoodLog);
		int age = -1;
		BC_ASSERT_EQUAL((int)lines.size(), 1, int, "%d");
		if (lines.empty()) return age;
		auto start = lines[0].text.find("age [");
		if (start != string::npos) age = atoi(lines[0].text.c_str() + start + strlen("age ["));
		ostringstream expected;
		expected << lastGoodLog << "using the remembered address of [" << host << "], age [" << age << "] s, lookup ["
		         << reason << "]";
		ASSERT_STRING_IS(lines[0].text, expected.str());
		BC_ASSERT_EQUAL(lines[0].level, BCTBX_LOG_ERROR, int, "%d");
		return age;
	}
	void checkLastGoodNotUsed() {
		BC_ASSERT_EQUAL((int)mLogs.find(lastGoodLog).size(), 0, int, "%d");
	}
	/* The channel tried these addresses, in this order. */
	void checkConnections(const vector<string> &expected) {
		string expectedText, text;
		for (const auto &address : expected)
			expectedText += "Trying to connect to [" + address + "]\n";
		for (const auto &line : mLogs.find("Trying to connect to ["))
			text += line.text + "\n";
		ASSERT_STRING_IS(text, expectedText);
	}

	fake_dns_server_t *mDns = nullptr;
	LogCapture mLogs;
	string mFile;
	LinphoneCore *mCore = nullptr;
	LinphoneCore *mOther = nullptr; // iterated too
	int mRegistered = 0;
	int mFailed = 0;

private:
	static void onRegistrationStateChanged(LinphoneCore *core,
	                                       BCTBX_UNUSED(LinphoneProxyConfig *cfg),
	                                       LinphoneRegistrationState state,
	                                       BCTBX_UNUSED(const char *message)) {
		auto self =
		    static_cast<LastGoodTest *>(linphone_core_cbs_get_user_data(linphone_core_get_current_callbacks(core)));
		if (state == LinphoneRegistrationOk) self->mRegistered++;
		else if (state == LinphoneRegistrationFailed) self->mFailed++;
	}
};

void checkRegisterAfterFailedLookup(const LastGoodTest::Settings &settings,
                                    fake_dns_failure_t failure,
                                    const char *reason,
                                    const char *connection) {
	LastGoodTest t;
	time_t confirmed = 0;
	t.answerDns(sipHost, "127.0.0.1", 60);
	BC_ASSERT_TRUE(t.registers([&] { t.startCore(settings); }));
	t.checkLastGoodNotUsed();
	t.checkConnections({connection});
	ASSERT_STRING_IS(t.savedAddresses(sipHost, &confirmed), "127.0.0.1");
	BC_ASSERT_LOWER((long)(time(nullptr) - confirmed), 5, long, "%ld");

	t.failDns(sipHost, failure);
	int queries = fake_dns_server_get_query_count(t.mDns, sipHost, FakeDnsA);
	uint64_t start = bctbx_get_cur_time_ms();
	BC_ASSERT_TRUE(t.registersOnNewConnection());
	BC_ASSERT_GREATER(fake_dns_server_get_query_count(t.mDns, sipHost, FakeDnsA), queries + 1, int, "%d");
	int age = t.checkLastGoodUsed(sipHost, reason);
	BC_ASSERT_GREATER(age, 0, int, "%d");
	BC_ASSERT_LOWER(age, 10, int, "%d");
	t.checkConnections({connection});
	auto connections = t.mLogs.find("Trying to connect to [");
	if (!connections.empty()) {
		/* 200 ms are the time without network */
		int elapsed = (int)(connections[0].time - start) - 200;
		ms_message("The connection started %i ms after the network came back", elapsed);
		if (failure == FakeDnsDrop) BC_ASSERT_GREATER(elapsed, 2990, int, "%d");
		BC_ASSERT_LOWER(elapsed, failure == FakeDnsDrop ? 3700 : 1000, int, "%d");
	}
	if (settings.proxy.find("tls") != string::npos) {
		BC_ASSERT_EQUAL((int)t.mLogs.find("now doing TLS handshake with cname=sip.example.org").size(), 1, int, "%d");
		BC_ASSERT_EQUAL((int)t.mLogs.find("SSL handshake finished").size(), 1, int, "%d");
	}
}

void registerAfterFailedLookup() {
	checkRegisterAfterFailedLookup({}, FakeDnsNxDomain, "failed", "TLS://127.0.0.1:5061");
}

void registerAfterFailedLookupWithIpv6() {
	LastGoodTest::Settings settings;
	settings.ipv6 = true;
	checkRegisterAfterFailedLookup(settings, FakeDnsNxDomain, "failed", "TLS://::ffff:127.0.0.1:5061");
}

void registerAfterFailedLookupOverTcp() {
	LastGoodTest::Settings settings;
	settings.proxy = "sip:sip.example.org:5060;transport=tcp";
	checkRegisterAfterFailedLookup(settings, FakeDnsNxDomain, "failed", "TCP://127.0.0.1:5060");
}

void registerWithoutDnsAnswer() {
	checkRegisterAfterFailedLookup({}, FakeDnsDrop, "timeout", "TLS://127.0.0.1:5061");
}

/* Without a port in the URI, the lookup asks for SRV records too. */
void registerWithoutDnsAnswerWithSrv() {
	LastGoodTest::Settings settings;
	settings.proxy = "sip:sip.example.org;transport=tls";
	checkRegisterAfterFailedLookup(settings, FakeDnsDrop, "timeout", "TLS://127.0.0.1:5061");
}

/* Like the login page of a Wi-Fi network, whose DNS gives its own address for each name. */
void addressWithBadCertificate() {
	LastGoodTest t;
	t.answerDns(sipHost, "127.0.0.1", 60);
	BC_ASSERT_TRUE(t.registers([&] { t.startCore({}); }));
	ASSERT_STRING_IS(t.savedAddresses(sipHost), "127.0.0.1");

	{
		/* The certificate on port 5062 has other names than sip.example.org. */
		TcpForwarder loginPage("127.0.0.2", 5061, 5062);
		if (!BC_ASSERT_TRUE(loginPage.isListening())) return;
		t.answerDns(sipHost, "127.0.0.2", 60);
		BC_ASSERT_FALSE(t.registersOnNewConnection());
		BC_ASSERT_GREATER(t.mFailed, 1, int, "%d");
		BC_ASSERT_GREATER(loginPage.getConnectionCount(), 1, int, "%d");
		t.checkConnections({"TLS://127.0.0.2:5061"});
		t.checkLastGoodNotUsed();
		ASSERT_STRING_IS(t.savedAddresses(sipHost), "127.0.0.1");
	}

	t.failDns(sipHost, FakeDnsNxDomain);
	BC_ASSERT_TRUE(t.registersOnNewConnection());
	t.checkLastGoodUsed(sipHost, "failed");
	t.checkConnections({"TLS://127.0.0.1:5061"});
}

void firstRememberedAddressDown() {
	LastGoodTest t;
	{
		TcpForwarder first("127.0.0.2", 5061, 5061);
		if (!BC_ASSERT_TRUE(first.isListening())) return;
		t.answerDns(sipHost, "127.0.0.2,127.0.0.1", 60);
		BC_ASSERT_TRUE(t.registers([&] { t.startCore({}); }));
		BC_ASSERT_EQUAL(first.getConnectionCount(), 1, int, "%d");
		ASSERT_STRING_IS(t.savedAddresses(sipHost), "127.0.0.2,127.0.0.1");
		linphone_core_set_network_reachable(t.mCore, FALSE);
		t.wait(200);
	}

	t.failDns(sipHost, FakeDnsNxDomain);
	BC_ASSERT_TRUE(t.registersOnNewConnection());
	t.checkLastGoodUsed(sipHost, "failed");
	t.checkConnections({"TLS://127.0.0.2:5061", "TLS://127.0.0.1:5061"});
	/* The handshake confirmed both addresses, with the one that works first, in the file too. */
	ASSERT_STRING_IS(t.savedAddresses(sipHost), "127.0.0.1,127.0.0.2");
	BC_ASSERT_TRUE(t.registersOnNewConnection());
	t.checkConnections({"TLS://127.0.0.1:5061"});
}

/* The connection goes through a forwarder, which counts the connections. */
void openConnectionAfterFailedLookup() {
	LastGoodTest t;
	LastGoodTest::Settings settings;
	/* Separates the two ages possible at the last lookup below, about 36 s after the handshake and 31 s after the first
	 * failed lookup: 36 s if only the handshake confirmed the address, 31 s if the remembered answer did too. */
	settings.maxAge = 33;
	TcpForwarder forwarder("127.0.0.2", 5061, 5061);
	if (!BC_ASSERT_TRUE(forwarder.isListening())) return;
	t.answerDns(sipHost, "127.0.0.2", 2);
	BC_ASSERT_TRUE(t.registers([&] { t.startCore(settings); }));

	t.failDns(sipHost, FakeDnsNxDomain);
	t.wait(5000);
	BC_ASSERT_TRUE(t.refreshesRegistration());
	int age = t.checkLastGoodUsed(sipHost, "failed");
	BC_ASSERT_GREATER(age, 3, int, "%d");
	BC_ASSERT_LOWER(age, 8, int, "%d");
	t.checkConnections({});
	BC_ASSERT_EQUAL(forwarder.getConnectionCount(), 1, int, "%d");

	/* The remembered answer is good for 30 s, so this refresh doesn't look the host up. */
	int queries = fake_dns_server_get_query_count(t.mDns, sipHost, FakeDnsA);
	BC_ASSERT_TRUE(t.refreshesRegistration());
	BC_ASSERT_EQUAL(fake_dns_server_get_query_count(t.mDns, sipHost, FakeDnsA), queries, int, "%d");
	t.checkLastGoodNotUsed();

	/* This one does. The address didn't confirm itself meanwhile, so it is too old. */
	t.wait(31000);
	BC_ASSERT_FALSE(t.refreshesRegistration());
	BC_ASSERT_GREATER(t.mFailed, 1, int, "%d");
	BC_ASSERT_GREATER(fake_dns_server_get_query_count(t.mDns, sipHost, FakeDnsA), queries + 1, int, "%d");
	t.checkLastGoodNotUsed();
	BC_ASSERT_EQUAL(forwarder.getConnectionCount(), 1, int, "%d");
}

/* Each fresh answer that has the address in use confirms it again. */
void openConnectionKeepsAddressFresh() {
	LastGoodTest t;
	LastGoodTest::Settings settings;
	settings.maxAge = 8;
	TcpForwarder forwarder("127.0.0.2", 5061, 5061);
	if (!BC_ASSERT_TRUE(forwarder.isListening())) return;
	t.answerDns(sipHost, "127.0.0.2", 2);
	BC_ASSERT_TRUE(t.registers([&] { t.startCore(settings); }));
	t.wait(6000);
	BC_ASSERT_TRUE(t.refreshesRegistration());
	t.checkLastGoodNotUsed();

	t.failDns(sipHost, FakeDnsNxDomain);
	t.wait(5000);
	/* The handshake is 11 s old, but the last fresh answer is 5 s old. */
	BC_ASSERT_TRUE(t.refreshesRegistration());
	int age = t.checkLastGoodUsed(sipHost, "failed");
	BC_ASSERT_GREATER(age, 4, int, "%d");
	BC_ASSERT_LOWER(age, 8, int, "%d");
	BC_ASSERT_EQUAL(forwarder.getConnectionCount(), 1, int, "%d");
}

void restart() {
	LastGoodTest t;
	time_t confirmed = 0;
	t.answerDns(sipHost, "127.0.0.1", 60);
	BC_ASSERT_TRUE(t.registers([&] { t.startCore({}); }));
	t.stopCore();
	ASSERT_STRING_IS(t.savedAddresses(sipHost, &confirmed), "127.0.0.1");

	t.failDns(sipHost, FakeDnsNxDomain);
	t.mLogs.clear();
	BC_ASSERT_TRUE(t.registers([&] { t.startCore({}); }));
	int age = t.checkLastGoodUsed(sipHost, "failed");
	BC_ASSERT_LOWER(abs((int)(time(nullptr) - confirmed) - age), 2, int, "%d");
	t.checkConnections({"TLS://127.0.0.1:5061"});
	t.stopCore();

	/* One minute before the maximum age */
	t.writeFile("127.0.0.1", time(nullptr) - 86400 + 60);
	t.mLogs.clear();
	BC_ASSERT_TRUE(t.registers([&] { t.startCore({}); }));
	age = t.checkLastGoodUsed(sipHost, "failed");
	BC_ASSERT_GREATER(age, 86340, int, "%d");
	BC_ASSERT_LOWER(age, 86350, int, "%d");
}

void restartWithExpiredFile() {
	LastGoodTest t;
	t.failDns(sipHost, FakeDnsNxDomain);
	/* Too old, then in the future */
	for (time_t confirmed : {time(nullptr) - 86401, time(nullptr) + 3600}) {
		t.writeFile("127.0.0.1", confirmed);
		t.mLogs.clear();
		BC_ASSERT_FALSE(t.registers([&] { t.startCore({}); }));
		BC_ASSERT_GREATER(t.mFailed, 1, int, "%d");
		t.checkLastGoodNotUsed();
		t.checkConnections({});
		t.stopCore();
	}
}

void fallbackOff() {
	LastGoodTest t;
	LastGoodTest::Settings settings;
	settings.fallback = false;
	t.answerDns(sipHost, "127.0.0.1", 60);
	BC_ASSERT_TRUE(t.registers([&] { t.startCore(settings); }));
	BC_ASSERT_NOT_EQUAL(bctbx_file_exist(t.mFile.c_str()), 0, int, "%d");

	t.failDns(sipHost, FakeDnsNxDomain);
	BC_ASSERT_FALSE(t.registersOnNewConnection());
	BC_ASSERT_GREATER(t.mFailed, 1, int, "%d");
	t.checkLastGoodNotUsed();
	t.checkConnections({});
	BC_ASSERT_NOT_EQUAL(bctbx_file_exist(t.mFile.c_str()), 0, int, "%d");
	t.stopCore();

	/* An existing file isn't read. */
	t.writeFile("127.0.0.1", time(nullptr));
	t.mLogs.clear();
	BC_ASSERT_FALSE(t.registers([&] { t.startCore(settings); }));
	t.checkLastGoodNotUsed();
	t.checkConnections({});
}

/* Calls, and returns the number of relay candidates that the caller gathered. */
int callWithIce(LastGoodTest &t, LinphoneCoreManager *callee) {
	int relayCandidates = 0;
	int incoming = callee->stat.number_of_LinphoneCallIncomingReceived;
	int released = callee->stat.number_of_LinphoneCallReleased;
	t.mLogs.clear();
	LinphoneCall *call = linphone_core_invite_address(t.mCore, callee->identity);
	if (!BC_ASSERT_PTR_NOT_NULL(call)) return -1;
	linphone_call_ref(call);
	if (BC_ASSERT_TRUE(
	        t.waitUntil([&] { return callee->stat.number_of_LinphoneCallIncomingReceived == incoming + 1; }, 20000))) {
		IceSession *session = linphone_call_get_ice_session(call);
		if (BC_ASSERT_PTR_NOT_NULL(session)) {
			const bctbx_list_t *it = ice_session_check_list(session, 0)->local_candidates;
			for (; it; it = it->next) {
				const auto candidate = static_cast<const IceCandidate *>(it->data);
				if (candidate->type != ICT_RelayedCandidate) continue;
				ms_message("Relay candidate %s:%i", candidate->taddr.ip, candidate->taddr.port);
				BC_ASSERT_STRING_EQUAL(candidate->taddr.ip, "127.0.0.1");
				BC_ASSERT_GREATER(candidate->taddr.port, 1, int, "%d");
				++relayCandidates;
			}
		}
		linphone_call_accept(linphone_core_get_current_call(callee->lc));
		BC_ASSERT_TRUE(
		    t.waitUntil([&] { return linphone_call_get_state(call) == LinphoneCallStateStreamsRunning; }, 10000));
	}
	linphone_call_terminate(call);
	BC_ASSERT_TRUE(t.waitUntil(
	    [&] {
		    return linphone_call_get_state(call) == LinphoneCallStateReleased &&
		           callee->stat.number_of_LinphoneCallReleased == released + 1;
	    },
	    10000));
	linphone_call_unref(call);
	return relayCandidates;
}

void setNewTurnPolicy(LinphoneCore *core, const string &endpoint) {
	LinphoneNatPolicy *policy = linphone_core_create_nat_policy(core);
	linphone_nat_policy_enable_ice(policy, TRUE);
	linphone_nat_policy_enable_turn(policy, TRUE);
	linphone_nat_policy_set_turn_configuration_endpoint(policy, endpoint.c_str());
	linphone_core_set_nat_policy(core, policy);
	linphone_nat_policy_unref(policy);
}

void turnAfterFailedLookup() {
	LinphoneCoreManager *pauline = linphone_core_manager_new("pauline_tcp_rc");
	string endpoint = string(linphone_core_get_account_creator_url(pauline->lc)) + "accounts/me/services/turn";
	{
		LastGoodTest t;
		t.answerDns(sipHost, "127.0.0.1", 60);
		t.answerDns(turnHost, "127.0.0.1", 60);
		t.answerDns("subscribe.example.org", "127.0.0.1", 60);
		BC_ASSERT_TRUE(t.registers([&] { t.startCore({}); }));
		t.mOther = pauline->lc;

		setNewTurnPolicy(t.mCore, endpoint);
		int expected = callWithIce(t, pauline);
		BC_ASSERT_GREATER(expected, 1, int, "%d");
		t.checkLastGoodNotUsed();
		ASSERT_STRING_IS(t.savedAddresses(turnHost), "127.0.0.1");
		/* The HTTP lookups don't confirm anything. */
		ASSERT_STRING_IS(t.savedAddresses("subscribe.example.org"), "");

		/* A policy keeps its first good answer, so use a new one. */
		t.failDns(turnHost, FakeDnsNxDomain);
		setNewTurnPolicy(t.mCore, endpoint);
		int queries = fake_dns_server_get_query_count(t.mDns, turnHost, FakeDnsA);
		BC_ASSERT_EQUAL(callWithIce(t, pauline), expected, int, "%d");
		t.checkLastGoodUsed(turnHost, "failed");
		BC_ASSERT_GREATER(fake_dns_server_get_query_count(t.mDns, turnHost, FakeDnsA), queries + 1, int, "%d");

		/* The policy doesn't keep a remembered answer: the next calls ask DNS, which still fails, then answers. */
		queries = fake_dns_server_get_query_count(t.mDns, turnHost, FakeDnsA);
		BC_ASSERT_EQUAL(callWithIce(t, pauline), expected, int, "%d");
		t.checkLastGoodUsed(turnHost, "failed");
		BC_ASSERT_GREATER(fake_dns_server_get_query_count(t.mDns, turnHost, FakeDnsA), queries + 1, int, "%d");

		t.answerDns(turnHost, "127.0.0.1", 60);
		queries = fake_dns_server_get_query_count(t.mDns, turnHost, FakeDnsA);
		BC_ASSERT_EQUAL(callWithIce(t, pauline), expected, int, "%d");
		t.checkLastGoodNotUsed();
		BC_ASSERT_GREATER(fake_dns_server_get_query_count(t.mDns, turnHost, FakeDnsA), queries + 1, int, "%d");
	}
	linphone_core_manager_destroy(pauline);
}

/* The TURN server is set without a port, so its SRV records give the port and the address. */
void turnThroughSrvAfterFailedLookup() {
	LinphoneCoreManager *pauline = linphone_core_manager_new("pauline_tcp_rc");
	string endpoint = string(linphone_core_get_account_creator_url(pauline->lc)) + "accounts/me/services/turn";
	{
		LastGoodTest t;
		t.answerDns(sipHost, "127.0.0.1", 60);
		t.answerDns(turnHost, "127.0.0.1", 60);
		t.answerDns("subscribe.example.org", "127.0.0.1", 60);
		BC_ASSERT_TRUE(t.registers([&] { t.startCore({}); }));
		t.mOther = pauline->lc;

		/* The first call gets the server, with its port, and the credentials. */
		setNewTurnPolicy(t.mCore, endpoint);
		int expected = callWithIce(t, pauline);
		BC_ASSERT_GREATER(expected, 1, int, "%d");
		LinphoneNatPolicy *policy = linphone_core_get_nat_policy(t.mCore);
		string server = linphone_nat_policy_get_stun_server(policy);
		string username = linphone_nat_policy_get_stun_server_username(policy);
		auto colon = server.find(':');
		string port = colon == string::npos ? "3478" : server.substr(colon + 1);

		auto setSrvPolicy = [&] {
			LinphoneNatPolicy *srvPolicy = linphone_core_create_nat_policy(t.mCore);
			linphone_nat_policy_enable_ice(srvPolicy, TRUE);
			linphone_nat_policy_enable_turn(srvPolicy, TRUE);
			linphone_nat_policy_set_stun_server(srvPolicy, turnSrvHost);
			linphone_nat_policy_set_stun_server_username(srvPolicy, username.c_str());
			linphone_core_set_nat_policy(t.mCore, srvPolicy);
			linphone_nat_policy_unref(srvPolicy);
		};
		fake_dns_server_answer(t.mDns, turnSrv, FakeDnsSRV, 60, (port + " " + turnHost).c_str());
		setSrvPolicy();
		BC_ASSERT_EQUAL(callWithIce(t, pauline), expected, int, "%d");
		t.checkLastGoodNotUsed();
		ASSERT_STRING_IS(t.savedAddresses(turnSrv), "127.0.0.1:" + port);
		ASSERT_STRING_IS(t.savedAddresses(turnSrvHost), "");

		/* A policy keeps its first good answer, so use a new one. */
		t.failDns(turnHost, FakeDnsNxDomain);
		for (auto failure : {FakeDnsNxDomain, FakeDnsDrop}) {
			t.failDns(turnSrvHost, failure);
			setSrvPolicy();
			BC_ASSERT_EQUAL(callWithIce(t, pauline), expected, int, "%d");
			t.checkLastGoodUsed(turnSrvHost, failure == FakeDnsDrop ? "timeout" : "failed");
		}
	}
	linphone_core_manager_destroy(pauline);
}

/* Several callers can wait for the lookup of the same policy. Each of them can cancel its own callback. */
void cancelledTurnLookup() {
	LastGoodTest t;
	t.failDns(sipHost, FakeDnsNxDomain);
	t.failDns(turnHost, FakeDnsDrop);
	t.writeFile("127.0.0.1", time(nullptr), turnHost);
	t.startCore({});
	LinphoneNatPolicy *cPolicy = linphone_core_create_nat_policy(t.mCore);
	NatPolicy *policy = NatPolicy::toCpp(cPolicy);
	policy->enableTurn(true);
	policy->setStunServer(string(turnHost) + ":3478");
	int first = 0, second = 0;

	auto firstHandle = policy->getStunServerAddrinfoAsync([&](const struct addrinfo *addresses) {
		BC_ASSERT_PTR_NOT_NULL(addresses);
		++first;
	});
	auto secondHandle = policy->getStunServerAddrinfoAsync([&](const struct addrinfo *) { ++second; });
	BC_ASSERT_NOT_EQUAL(firstHandle, 0, unsigned, "%u");
	BC_ASSERT_NOT_EQUAL(secondHandle, 0, unsigned, "%u");
	BC_ASSERT_NOT_EQUAL(firstHandle, secondHandle, unsigned, "%u");
	policy->cancelAsync(secondHandle);
	BC_ASSERT_TRUE(t.waitUntil([&] { return first == 1; }, 10000));
	t.wait(300);
	BC_ASSERT_EQUAL(first, 1, int, "%d");
	BC_ASSERT_EQUAL(second, 0, int, "%d");
	t.checkLastGoodUsed(turnHost, "timeout");

	/* The first callback cancels the second one, like a call that ends another one. */
	first = second = 0;
	secondHandle = 0;
	policy->getStunServerAddrinfoAsync([&](const struct addrinfo *) {
		++first;
		policy->cancelAsync(secondHandle);
	});
	secondHandle = policy->getStunServerAddrinfoAsync([&](const struct addrinfo *) { ++second; });
	BC_ASSERT_TRUE(t.waitUntil([&] { return first == 1; }, 10000));
	t.wait(300);
	BC_ASSERT_EQUAL(first, 1, int, "%d");
	BC_ASSERT_EQUAL(second, 0, int, "%d");

	/* There is no handle when the callback has already been called: first a lookup, then its answer, which is kept. */
	first = second = 0;
	t.answerDns(turnHost, "127.0.0.1", 60);
	BC_ASSERT_NOT_EQUAL(policy->getStunServerAddrinfoAsync([&](const struct addrinfo *) { ++first; }), 0, unsigned,
	                    "%u");
	BC_ASSERT_TRUE(t.waitUntil([&] { return first == 1; }, 10000));
	BC_ASSERT_EQUAL(policy->getStunServerAddrinfoAsync([&](const struct addrinfo *) { ++second; }), 0, unsigned, "%u");
	BC_ASSERT_EQUAL(second, 1, int, "%d");
	linphone_nat_policy_unref(cPolicy);
}

/* The call ends while it waits for a lookup that another caller of its policy has started. Its callback must not be
 * called later, because the call is destroyed. If it is, it writes an "ICE: " log line, or it crashes before.
 * AddressSanitizer reports it in both cases. */
void callEndedDuringTurnLookup() {
	LastGoodTest t;
	LogCapture iceLogs("liblinphone");
	LastGoodTest::Settings settings;
	settings.waitMs = 8000; // the call must be released before
	t.failDns(sipHost, FakeDnsNxDomain);
	t.failDns(turnHost, FakeDnsDrop);
	t.writeFile("127.0.0.1", time(nullptr), turnHost);
	t.startCore(settings);
	LinphoneNatPolicy *policy = linphone_core_create_nat_policy(t.mCore);
	linphone_nat_policy_enable_ice(policy, TRUE);
	linphone_nat_policy_enable_turn(policy, TRUE);
	linphone_nat_policy_set_stun_server(policy, (string(turnHost) + ":3478").c_str());
	linphone_core_set_nat_policy(t.mCore, policy);

	int called = 0;
	NatPolicy::toCpp(policy)->getStunServerAddrinfoAsync([&](const struct addrinfo *) { ++called; });
	LinphoneCall *call = linphone_core_invite(t.mCore, "sip:pauline@sip.example.org");
	if (BC_ASSERT_PTR_NOT_NULL(call)) {
		linphone_call_ref(call);
		t.wait(500);
		BC_ASSERT_EQUAL(linphone_call_get_state(call), LinphoneCallStateOutgoingInit, int, "%d");
		linphone_call_terminate(call);
		BC_ASSERT_TRUE(t.waitUntil([&] { return linphone_call_get_state(call) == LinphoneCallStateReleased; }, 5000));
		linphone_call_unref(call);
	}
	BC_ASSERT_EQUAL(called, 0, int, "%d"); /* the lookup still waits */
	iceLogs.clear();
	BC_ASSERT_TRUE(t.waitUntil([&] { return called == 1; }, 12000));
	t.wait(300);
	BC_ASSERT_EQUAL(called, 1, int, "%d");
	BC_ASSERT_EQUAL((int)iceLogs.find("ICE: ").size(), 0, int, "%d");
	t.checkLastGoodUsed(turnHost, "timeout");
	linphone_nat_policy_unref(policy);
}

/* The core gets a new TURN policy while a call waits for the lookup of the first one, and the call gathers its
 * candidates again. The lookup of the new policy fails at once, so this second gathering isn't in progress. */
void checkTurnPolicyChangedDuringLookup(bool endCall) {
	LastGoodTest t;
	LogCapture iceLogs("liblinphone");
	t.failDns(sipHost, FakeDnsNxDomain);
	t.failDns(turnHost, FakeDnsNxDomain);
	fake_dns_server_set_delay(t.mDns, turnHost, FakeDnsA, 1500);
	t.startCore({});
	auto setPolicy = [&](const string &server) {
		LinphoneNatPolicy *policy = linphone_core_create_nat_policy(t.mCore);
		linphone_nat_policy_enable_ice(policy, TRUE);
		linphone_nat_policy_enable_turn(policy, TRUE);
		linphone_nat_policy_set_stun_server(policy, server.c_str());
		linphone_core_set_nat_policy(t.mCore, policy);
		linphone_nat_policy_unref(policy);
	};
	setPolicy(string(turnHost) + ":3478");
	/* An app can keep a policy that it has replaced, so the lookup goes on after the end of the call. */
	LinphoneNatPolicy *keptPolicy = endCall ? linphone_nat_policy_ref(linphone_core_get_nat_policy(t.mCore)) : nullptr;

	/* The INVITE waits for the end of the gathering. The main loop doesn't run before the second one. */
	LinphoneCall *call = linphone_core_invite(t.mCore, "sip:pauline@sip.example.org");
	if (BC_ASSERT_PTR_NOT_NULL(call)) {
		linphone_call_ref(call);
		BC_ASSERT_EQUAL(linphone_call_get_state(call), LinphoneCallStateOutgoingInit, int, "%d");

		/* What a call does to recover from a connection loss, without the reINVITE */
		setPolicy("turn2.example.org:3478");
		auto stack = static_cast<belle_sip_stack_t *>(linphone_core_get_sal(t.mCore)->getStackImpl());
		auto session = LinphonePrivate::Call::toCpp(call)->getMediaSession();
		session->setNatPolicy(NatPolicy::toCpp(linphone_core_get_nat_policy(t.mCore))->getSharedFromThis());
		belle_sip_stack_set_resolver_send_error(stack, -1);
		BC_ASSERT_FALSE(session->getStreamsGroup().prepare());
		belle_sip_stack_set_resolver_send_error(stack, 0);
		session = nullptr;
		BC_ASSERT_EQUAL(linphone_call_get_state(call), LinphoneCallStateOutgoingInit, int, "%d");

		if (endCall) {
			linphone_call_terminate(call);
			BC_ASSERT_TRUE(
			    t.waitUntil([&] { return linphone_call_get_state(call) == LinphoneCallStateReleased; }, 1000));
			linphone_call_unref(call);
			iceLogs.clear();
			t.wait(3000);
			BC_ASSERT_EQUAL((int)iceLogs.find("ICE: ").size(), 0, int, "%d");
		} else {
			/* The INVITE leaves when the first lookup ends. It fails then, because the SIP host has no address. */
			BC_ASSERT_TRUE(
			    t.waitUntil([&] { return linphone_call_get_state(call) != LinphoneCallStateOutgoingInit; }, 10000));
			BC_ASSERT_GREATER((int)iceLogs.find("to LinphoneCallOutgoingProgress").size(), 1, int, "%d");
			linphone_call_terminate(call);
			linphone_call_unref(call);
		}
	}
	if (keptPolicy) linphone_nat_policy_unref(keptPolicy);
}

void turnPolicyChangedDuringLookup() {
	checkTurnPolicyChangedDuringLookup(false);
}

void callEndedAfterTurnPolicyChange() {
	checkTurnPolicyChangedDuringLookup(true);
}

test_t dns_last_good_tests[] = {
    TEST_NO_TAG("Register after a failed lookup", registerAfterFailedLookup),
    TEST_NO_TAG("Register after a failed lookup with IPv6 on", registerAfterFailedLookupWithIpv6),
    TEST_NO_TAG("Register after a failed lookup over TCP", registerAfterFailedLookupOverTcp),
    TEST_NO_TAG("Register when DNS doesn't answer", registerWithoutDnsAnswer),
    TEST_NO_TAG("Register when DNS doesn't answer with SRV", registerWithoutDnsAnswerWithSrv),
    TEST_NO_TAG("Address with a bad certificate", addressWithBadCertificate),
    TEST_NO_TAG("First remembered address down", firstRememberedAddressDown),
    TEST_NO_TAG("Open connection after a failed lookup", openConnectionAfterFailedLookup),
    TEST_NO_TAG("Open connection keeps its address fresh", openConnectionKeepsAddressFresh),
    TEST_NO_TAG("Restart", restart),
    TEST_NO_TAG("Restart with an expired file", restartWithExpiredFile),
    TEST_NO_TAG("TURN after a failed lookup", turnAfterFailedLookup),
    TEST_NO_TAG("TURN found through SRV after a failed lookup", turnThroughSrvAfterFailedLookup),
    TEST_NO_TAG("TURN lookup with a cancelled callback", cancelledTurnLookup),
    TEST_NO_TAG("Call ended during the TURN lookup", callEndedDuringTurnLookup),
    TEST_NO_TAG("TURN policy changed during its lookup", turnPolicyChangedDuringLookup),
    TEST_NO_TAG("Call ended after a TURN policy change", callEndedAfterTurnPolicyChange),
    TEST_NO_TAG("Fallback off", fallbackOff),
};

} // namespace

test_suite_t dns_last_good_test_suite = {"DNS last good",
                                         nullptr,
                                         nullptr,
                                         liblinphone_tester_before_each,
                                         liblinphone_tester_after_each,
                                         sizeof(dns_last_good_tests) / sizeof(dns_last_good_tests[0]),
                                         dns_last_good_tests,
                                         0};
