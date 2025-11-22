#pragma once

#include <string>
#include <string_view>
#include <vector>
#include <list>
#include <map>
#include <mutex>
#include <thread>
#include <stop_token>
#include <cstdint>
#include "ip_types.hpp"

#define WIN32_LEAN_AND_MEAN
#pragma comment(lib, "ws2_32.lib")
#include <WinSock2.h>
#include <WS2tcpip.h>

class server
{
public:

	//CONSTRUCTORS & STUFF

	explicit server(IP_TYPE, std::uint16_t);
	~server();

	//METHODS & STUFF

	IP_TYPE ip_type() const noexcept;
	std::string ip_address() const noexcept;
	std::uint16_t port_number() const noexcept;
	std::vector<std::string> connected_clients() const noexcept;

	std::map<std::string, std::string> received_all() const noexcept;
	std::string received_from(std::string_view) const noexcept;
	void clear_received() noexcept;
	void send_all(std::string_view);

private:

	void listen_func(std::stop_token, SOCKET, std::size_t);

	struct Client
	{
		bool m_connectionStatus;
		SOCKET m_socket;
		std::string m_ipAddress;
		std::string m_receivedData;
	};

	mutable std::mutex m_mtx;
	std::stop_source m_src;
	std::jthread m_acceptThread;
	std::list<std::jthread> m_listenThreads; // important to prevent reallocation
	std::vector<Client> m_clients;

	inline static const std::size_t s_bufferSize = 1024;

	WSAData m_wsa;
	IP_TYPE m_ipType;
	std::string m_ipAddress;
	std::uint16_t m_portNumber;
	addrinfo* m_serverAddress;
	SOCKET m_serverSocket;
};