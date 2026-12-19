// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later
// Copyright (C) 2013 celeron55, Perttu Ahola <celeron55@gmail.com>

#include "socket.h"

#include <iostream>
#include <cstring>
#include "util/numeric.h"
#include "constants.h"
#include "log.h"
#include "networkexceptions.h"

#ifdef _WIN32
#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include "util/string.h"
#define LAST_SOCKET_ERR() WSAGetLastError()
#define SOCKET_ERR_STR(e) itos(e)
typedef int socklen_t;
#else
#include <cerrno>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <fcntl.h>
#ifdef __PS3__
#include "../../cmake/ps3_poll.h"
#else
#include <poll.h>
#endif
#include <unistd.h>
#include <arpa/inet.h>
#define LAST_SOCKET_ERR() (errno)
#define SOCKET_ERR_STR(e) strerror(e)
#endif

static bool g_sockets_initialized = false;

// Initialize sockets
void sockets_init()
{
#ifdef _WIN32
	// Windows needs sockets to be initialized before use
	WSADATA WsaData;
	if (WSAStartup(MAKEWORD(2, 2), &WsaData) != NO_ERROR)
		throw SocketException("WSAStartup failed");
#endif
	g_sockets_initialized = true;
}

void sockets_cleanup()
{
#ifdef _WIN32
	// On Windows, cleanup sockets after use
	WSACleanup();
#endif
	g_sockets_initialized = false;
}

/*
	UDPSocket
*/

void UDPSocket::Init(bool ipv6)
{
	if (!g_sockets_initialized) {
		throw SocketException("Sockets not initialized");
	}

	if (m_handle >= 0) {
		throw SocketException("Cannot initialize socket twice");
	}

#ifdef __PS3__
	(void)ipv6;
	m_addr_family = AF_INET;
#else
	// Use IPv6 if specified
	m_addr_family = ipv6 ? AF_INET6 : AF_INET;
#endif
	m_handle = socket(m_addr_family, SOCK_DGRAM, IPPROTO_UDP);

	if (m_handle < 0) {
		auto msg = std::string("Failed to create socket: ") +
			SOCKET_ERR_STR(LAST_SOCKET_ERR());
		verbosestream << msg << std::endl;
		throw SocketException(msg);
	}

	setTimeoutMs(0);
}

void UDPSocket::Close()
{
	if (m_handle >= 0) {
#ifdef _WIN32
		closesocket(m_handle);
#else
		close(m_handle);
#endif
	}
	m_handle = -1;
}

void UDPSocket::Bind(Address addr)
{
	if (m_handle == -1)
		Init(addr.isIPv6());
	if (addr.getFamily() != m_addr_family)
		throw SocketException("Socket and bind address families do not match");

	int ret = 0;
#ifdef __PS3__
	struct sockaddr_in address = {};
	address.sin_family = AF_INET;
	address.sin_addr = addr.getAddress();
	address.sin_port = htons(addr.getPort());
	ret = bind(m_handle, (const struct sockaddr *)&address, sizeof(address));
#else
	if (m_addr_family == AF_INET6) {
		int value = 0;
		if (setsockopt(m_handle, IPPROTO_IPV6, IPV6_V6ONLY,
				reinterpret_cast<char *>(&value), sizeof(value)) != 0)
			throw SocketException(SOCKET_ERR_STR(LAST_SOCKET_ERR()));
		struct sockaddr_in6 address = {};
		address.sin6_family = AF_INET6;
		address.sin6_addr = addr.getAddress6();
		address.sin6_port = htons(addr.getPort());
		ret = bind(m_handle, (const struct sockaddr *)&address, sizeof(address));
	} else {
		struct sockaddr_in address = {};
		address.sin_family = AF_INET;
		address.sin_addr = addr.getAddress();
		address.sin_port = htons(addr.getPort());
		ret = bind(m_handle, (const struct sockaddr *)&address, sizeof(address));
	}
#endif
	if (ret < 0)
		throw SocketException("Failed to bind socket");
}

Address UDPSocket::GetLocalAddress()
{
	assert(m_handle >= 0);
#ifdef __PS3__
	struct sockaddr_in addr = {};
	socklen_t addr_len = sizeof(addr);
	if (getsockname(m_handle, (struct sockaddr *)&addr, &addr_len) != 0)
		throw SocketException(std::string("Failed to get socket port: ") + SOCKET_ERR_STR(LAST_SOCKET_ERR()));
	return Address(ntohl(addr.sin_addr.s_addr), ntohs(addr.sin_port));
#else
	struct sockaddr_storage addr;
	socklen_t addr_len = sizeof(addr);
	if (getsockname(m_handle, (struct sockaddr*)&addr, &addr_len) != 0)
		throw SocketException(std::string("Failed to get socket port: ") + SOCKET_ERR_STR(LAST_SOCKET_ERR()));
	if (addr.ss_family == AF_INET6) {
		auto *addr_v6 = reinterpret_cast<struct sockaddr_in6*>(&addr);
		u16 port = ntohs(addr_v6->sin6_port);
		IPv6AddressBytes bytes;
		memcpy(bytes.bytes, addr_v6->sin6_addr.s6_addr, sizeof(bytes.bytes));
		return Address(&bytes, port);
	}
	struct sockaddr_in *addr_v4 = (struct sockaddr_in *)&addr;
	return Address(ntohl(addr_v4->sin_addr.s_addr), ntohs(addr_v4->sin_port));
#endif
}

void UDPSocket::Send(const Address &destination, const void *data, int size)
{
	bool dumping_packet = false;
	if (INTERNET_SIMULATOR)
		dumping_packet = myrand() % INTERNET_SIMULATOR_PACKET_LOSS == 0;
	if (dumping_packet) {
		tracestream << "UDPSocket::Send(): INTERNET_SIMULATOR: dumping packet." << std::endl;
		return;
	}
	if (destination.getFamily() != m_addr_family)
		throw SendFailedException("Address family mismatch");
	int sent;
#ifdef __PS3__
	struct sockaddr_in address = {};
	address.sin_family = AF_INET;
	address.sin_addr = destination.getAddress();
	address.sin_port = htons(destination.getPort());
	sent = sendto(m_handle, (const char *)data, size, 0,
			(struct sockaddr *)&address, sizeof(address));
#else
	if (m_addr_family == AF_INET6) {
		struct sockaddr_in6 address = {};
		address.sin6_family = AF_INET6;
		address.sin6_addr = destination.getAddress6();
		address.sin6_port = htons(destination.getPort());
		sent = sendto(m_handle, (const char *)data, size, 0,
				(struct sockaddr *)&address, sizeof(address));
	} else {
		struct sockaddr_in address = {};
		address.sin_family = AF_INET;
		address.sin_addr = destination.getAddress();
		address.sin_port = htons(destination.getPort());
		sent = sendto(m_handle, (const char *)data, size, 0,
				(struct sockaddr *)&address, sizeof(address));
	}
#endif
	if (sent != size)
		throw SendFailedException("Failed to send packet");
}

int UDPSocket::Receive(Address &sender, void *data, int size)
{
	assert(m_timeout_ms >= 0);
	if (!WaitData(m_timeout_ms))
		return -1;
	size = MYMAX(size, 0);
	int received;
#ifdef __PS3__
	struct sockaddr_in address = {};
	socklen_t address_len = sizeof(address);
	received = recvfrom(m_handle, (char *)data, size, 0,
			(struct sockaddr *)&address, &address_len);
	if (received < 0)
		return -1;
	sender = Address(ntohl(address.sin_addr.s_addr), ntohs(address.sin_port));
#else
	if (m_addr_family == AF_INET6) {
		struct sockaddr_in6 address = {};
		socklen_t address_len = sizeof(address);
		received = recvfrom(m_handle, (char *)data, size, 0,
				(struct sockaddr *)&address, &address_len);
		if (received < 0)
			return -1;
		IPv6AddressBytes bytes;
		memcpy(bytes.bytes, address.sin6_addr.s6_addr, sizeof(bytes.bytes));
		sender = Address(&bytes, ntohs(address.sin6_port));
	} else {
		struct sockaddr_in address = {};
		socklen_t address_len = sizeof(address);
		received = recvfrom(m_handle, (char *)data, size, 0,
				(struct sockaddr *)&address, &address_len);
		if (received < 0)
			return -1;
		sender = Address(ntohl(address.sin_addr.s_addr), ntohs(address.sin_port));
	}
#endif
	return received;
}

void UDPSocket::setTimeoutMs(int timeout_ms)
{
	m_timeout_ms = timeout_ms;
}

bool UDPSocket::WaitData(int timeout_ms)
{
	timeout_ms = MYMAX(timeout_ms, 0);

#ifdef _WIN32
	WSAPOLLFD pfd;
	pfd.fd = m_handle;
	pfd.events = POLLRDNORM;

	int result = WSAPoll(&pfd, 1, timeout_ms);
#else
	struct pollfd pfd;
	pfd.fd = m_handle;
	pfd.events = POLLIN;

	int result = poll(&pfd, 1, timeout_ms);
#endif

	if (result == 0) {
		return false; // No data
	} else if (result > 0) {
		// There might be data
		return pfd.revents != 0;
	}

	// Error case
	int e = LAST_SOCKET_ERR();

#ifdef _WIN32
	if (e == WSAEINTR || e == WSAEBADF) {
#else
	if (e == EINTR || e == EBADF) {
#endif
		// N.B. poll() fails when sockets are destroyed on Connection's dtor
		// with EBADF. Instead of doing tricky synchronization, allow this
		// thread to exit but don't throw an exception.
		return false;
	}

	tracestream << (int)m_handle << ": poll failed: "
		<< SOCKET_ERR_STR(e) << std::endl;

	throw SocketException("poll failed");
}
