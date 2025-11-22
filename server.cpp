#include "server.hpp"

#include <string>
#include <string_view>
#include <stdexcept>
#include <vector>
#include <map>
#include <utility>
#include <algorithm>
#include <mutex>
#include <thread>
#include <cstdint>
#include <cstddef>
#include "ip_types.hpp"

#define WIN32_LEAN_AND_MEAN
#pragma comment(lib, "ws2_32.lib")
#include <WinSock2.h>
#include <WS2tcpip.h>

server::server(IP_TYPE ipType, std::uint16_t portNumber)
	: m_ipType{ipType}, m_portNumber{portNumber}, m_serverAddress{nullptr},
	m_serverSocket{INVALID_SOCKET}
{
	const bool wsaSuccess = WSAStartup(MAKEWORD(2, 2), &m_wsa) == 0;
	if (!wsaSuccess)
		throw std::runtime_error{ "Failed to set up winsock" };

	addrinfo hints{};
	switch (ipType)
	{
	case IP_TYPE::IPV4:
		hints.ai_family = AF_INET;
		break;
	case IP_TYPE::IPV6:
		hints.ai_family = AF_INET6;
		break;
	}
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_flags = AI_PASSIVE;

	const std::string portNumberAsStr{ std::to_string(portNumber) };
	const bool serverAddressSuccess
		= getaddrinfo(nullptr, portNumberAsStr.data(), &hints, &m_serverAddress) == 0;
	if (!serverAddressSuccess)
		throw std::runtime_error{ "Failed to configure local machine's ip address" };

	char host[NI_MAXHOST];
	const bool getnameinfoSuccess = getnameinfo(
		m_serverAddress->ai_addr, m_serverAddress->ai_addrlen,
		host, sizeof(host),
		nullptr, 0,
		NI_NUMERICHOST
	) == 0;
	if (!getnameinfoSuccess)
		throw std::runtime_error{ "Failed to save server's ip address" };
	m_ipAddress = host;

	m_serverSocket = socket(
		m_serverAddress->ai_family,
		m_serverAddress->ai_socktype,
		m_serverAddress->ai_protocol
	);
	if (m_serverSocket == INVALID_SOCKET)
		throw std::runtime_error{ "Failed to set up server socket" };

	const bool bindSuccess
		= bind(m_serverSocket, m_serverAddress->ai_addr, m_serverAddress->ai_addrlen) == 0;
	if (!bindSuccess)
		throw std::runtime_error{ "Failed to bind server socket to local machine's ip address" };

	const bool listenSuccess = listen(m_serverSocket, SOMAXCONN) == 0;
	if (!listenSuccess)
		throw std::runtime_error{ "Failed to listen for incoming connections" };

	m_acceptThread = std::jthread{ [this](std::stop_token st) {
		while (!st.stop_requested())
		{
			sockaddr_storage clientAddress{};
			int clientAddressSize = static_cast<int>(sizeof(clientAddress));

			SOCKET clientSocket = accept(
				m_serverSocket,
				(sockaddr*)&clientAddress,
				&clientAddressSize
			);
			if (clientSocket == INVALID_SOCKET)
				continue;

			char host[NI_MAXHOST];
			const bool getnameinfoSuccess = getnameinfo(
				(sockaddr*)&clientAddress, clientAddressSize,
				host, sizeof(host),
				nullptr, 0,
				NI_NUMERICHOST
			) == 0;
			if (!getnameinfoSuccess)
			{
				closesocket(clientSocket);
				continue;
			}

			std::lock_guard<std::mutex> lck{ m_mtx };
			m_clients.emplace_back(
				Client{
					.m_connectionStatus = true,
					.m_socket = clientSocket,
					.m_ipAddress = host,
					.m_receivedData = ""
				}
			);
			m_listenThreads.emplace_back(
				&server::listen_func, this, m_src.get_token(), clientSocket, m_listenThreads.size()
			);
		}
	}, m_src.get_token() };
}

server::~server()
{
	freeaddrinfo(m_serverAddress);
	m_src.request_stop();

	if (m_serverSocket != INVALID_SOCKET)
		closesocket(m_serverSocket);

	if (m_acceptThread.joinable())
		m_acceptThread.join();
	
	for (std::jthread& thrRef : m_listenThreads)
		if (thrRef.joinable())
			thrRef.join();

	WSACleanup();
}

IP_TYPE server::ip_type() const noexcept
{
	return m_ipType;
}

std::string server::ip_address() const noexcept
{
	return m_ipAddress;
}

std::uint16_t server::port_number() const noexcept
{
	return m_portNumber;
}

std::vector<std::string> server::connected_clients() const noexcept
{
	std::lock_guard<std::mutex> lck{ m_mtx };

	std::vector<std::string> output;
	for (std::size_t i = 0; i < m_clients.size(); ++i)
		if (m_clients[i].m_connectionStatus)
			output.emplace_back(m_clients[i].m_ipAddress);

	return output;
}

std::map<std::string, std::string> server::received_all() const noexcept
{
	std::lock_guard<std::mutex> lck{ m_mtx };
	
	std::map<std::string, std::string> output;
	for (std::size_t i = 0; i < m_clients.size(); ++i)
	{
		const std::string& clientIpAddress{ m_clients[i].m_ipAddress };
		const std::string& receivedData{ m_clients[i].m_receivedData };

		if (auto iter = output.find(clientIpAddress); iter != output.end())
			iter->second.insert(iter->second.end(), receivedData.begin(), receivedData.end());
		else
			output.emplace(clientIpAddress, receivedData);
	}

	return output;
}

std::string server::received_from(std::string_view clientIpAddress) const noexcept
{
	std::lock_guard<std::mutex> lck{ m_mtx };

	std::string output;
	for (std::size_t i = 0; i < m_clients.size(); ++i)
		if (m_clients[i].m_ipAddress == clientIpAddress)
			output += m_clients[i].m_receivedData;

	return output;
}

void server::clear_received() noexcept
{
	std::lock_guard<std::mutex> lck{ m_mtx };

	for (Client& client : m_clients)
		client.m_receivedData.clear();
}

void server::send_all(std::string_view message)
{
	std::lock_guard<std::mutex> lck{ m_mtx };

	for (std::size_t i = 0; i < m_clients.size(); ++i)
		if (m_clients[i].m_connectionStatus)
		{
			SOCKET clientSocket = m_clients[i].m_socket;
			std::size_t index = 0;

			while (index < message.size())
			{
				const int bytesSent = send(
					clientSocket,
					message.data() + index,
					std::min<int>(s_bufferSize, static_cast<int>(message.size() - index)),
					0
				);

				if (bytesSent <= 0)
					break;

				index += bytesSent;
			}
		}
}

void server::listen_func(std::stop_token st, SOCKET clientSocket, std::size_t clientIndex)
{
	while (!st.stop_requested())
	{
		std::string buffer(s_bufferSize, '\0');

		const int bytesReceived = recv(clientSocket, buffer.data(), s_bufferSize, 0);
		if (bytesReceived <= 0)
			break;

		std::lock_guard<std::mutex> lck{ m_mtx };
		m_clients[clientIndex].m_receivedData += std::string_view(buffer.data(), bytesReceived);
	}

	{
		std::lock_guard<std::mutex> lck{ m_mtx };
		m_clients[clientIndex].m_connectionStatus = false;
		closesocket(clientSocket);
	}
}