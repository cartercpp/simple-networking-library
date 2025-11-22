#pragma once

#include <string>
#include <string_view>
#include <mutex>
#include <thread>
#include <stop_token>
#include <cstdint>
#include "ip_types.hpp"

#define WIN32_LEAN_AND_MEAN
#pragma comment(lib, "ws2_32.lib")
#include <WinSock2.h>
#include <WS2tcpip.h>

class client
{
public:

	//CONSTRUCTORS & STUFF

	explicit client(std::string_view, IP_TYPE, std::uint16_t);
	~client();

	//METHODS & STUFF

	IP_TYPE ip_type() const noexcept;
	std::string server_ip_address() const noexcept;
	std::uint16_t server_port_number() const noexcept;

	std::string received() const noexcept;
	void clear_received() noexcept;
	bool send_to_server(std::string_view);

private:

	void listen_func(std::stop_token st);

	mutable std::mutex m_mtx;
	std::stop_source m_src;
	std::jthread m_listenThread;
	std::string m_receivedData;

	inline static const std::size_t s_bufferSize = 1024;

	WSAData m_wsa;
	IP_TYPE m_ipType;
	std::string m_ipAddress;
	std::uint16_t m_portNumber;
	addrinfo* m_serverAddress;
	SOCKET m_clientSocket;
};