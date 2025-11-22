#include "client.hpp"

#include <string>
#include <string_view>
#include <stdexcept>
#include <mutex>
#include <thread>
#include <stop_token>
#include <cstdint>
#include "ip_types.hpp"

#define WIN32_LEAN_AND_MEAN
#pragma comment(lib, "ws2_32.lib")
#include <WinSock2.h>
#include <WS2tcpip.h>

client::client(std::string_view serverIpAddress, IP_TYPE ipType, std::uint16_t portNumber)
	: m_ipType{ ipType }, m_ipAddress{ serverIpAddress }, m_portNumber{ portNumber }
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

	const std::string portAsStr{ std::to_string(portNumber) };
	const bool serverAddressSuccess
		= getaddrinfo(serverIpAddress.data(), portAsStr.data(), &hints, &m_serverAddress) == 0;
	if (!serverAddressSuccess)
		throw std::runtime_error{ "Failed to configure server's ip address" };

	m_clientSocket = socket(
		m_serverAddress->ai_family,
		m_serverAddress->ai_socktype,
		m_serverAddress->ai_protocol
	);
	if (m_clientSocket == INVALID_SOCKET)
		throw std::runtime_error{ "Failed to create client socket" };

	const bool connectSuccess
		= connect(m_clientSocket, m_serverAddress->ai_addr, m_serverAddress->ai_addrlen) == 0;
	if (!connectSuccess)
		throw std::runtime_error{ "Failed to connect to server" };

	m_listenThread = std::jthread{ &client::listen_func, this, m_src.get_token() };
}

client::~client()
{
	freeaddrinfo(m_serverAddress);
	m_src.request_stop();

	if (m_clientSocket != INVALID_SOCKET)
		closesocket(m_clientSocket);

	if (m_listenThread.joinable())
		m_listenThread.join();
	
	WSACleanup();
}

IP_TYPE client::ip_type() const noexcept
{
	return m_ipType;
}

std::string client::server_ip_address() const noexcept
{
	return m_ipAddress;
}

std::uint16_t client::server_port_number() const noexcept
{
	return m_portNumber;
}

std::string client::received() const noexcept
{
	std::lock_guard<std::mutex> lck{ m_mtx };
	return m_receivedData;
}

void client::clear_received() noexcept
{
	std::lock_guard<std::mutex> lck{ m_mtx };
	m_receivedData.clear();
}

bool client::send_to_server(std::string_view message)
{
	std::size_t index = 0;

	while (index < message.size())
	{
		const int bytesSent = send(
			m_clientSocket,
			message.data() + index,
			std::min<int>(s_bufferSize, static_cast<int>(message.size() - index)),
			0
		);

		if (bytesSent <= 0)
			return false;

		index += bytesSent;
	}

	return true;
}

void client::listen_func(std::stop_token st)
{
	while (!st.stop_requested())
	{
		std::string buffer(s_bufferSize, '\0');
		const int bytesReceived = recv(
			m_clientSocket,
			buffer.data(),
			s_bufferSize,
			0
		);

		if (bytesReceived <= 0)
			return;

		std::lock_guard<std::mutex> lck{ m_mtx };
		m_receivedData += std::string_view(buffer.data(), bytesReceived);
	}
}