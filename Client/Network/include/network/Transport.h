#ifndef NETWORK_TRANSPORT_H
#define NETWORK_TRANSPORT_H

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

struct _ENetHost;
struct _ENetPacket;
struct _ENetPeer;

namespace RBX::Network {

class BitStream;
class Transport;

enum MessageId : unsigned char
{
	ID_INTERNAL_PING = 0,
	ID_CONNECTED_PONG = 3,
	ID_CONNECTION_REQUEST = 4,
	ID_CONNECTION_REQUEST_ACCEPTED = 13,
	ID_CONNECTION_ATTEMPT_FAILED = 14,
	ID_NEW_INCOMING_CONNECTION = 16,
	ID_NO_FREE_INCOMING_CONNECTIONS = 17,
	ID_DISCONNECTION_NOTIFICATION = 18,
	ID_CONNECTION_LOST = 19,
	ID_INVALID_PASSWORD = 22,
	ID_TIMESTAMP = 24,
	ID_USER_PACKET_ENUM = 75
};

const char* messageIdToString(unsigned char id);

std::uint32_t getTime();

enum PacketPriority
{
	HIGH_PRIORITY,
	MEDIUM_PRIORITY,
	NUMBER_OF_PRIORITIES
};

enum PacketReliability
{
	UNRELIABLE,
	RELIABLE,
	RELIABLE_ORDERED
};

enum PluginReceiveResult
{
	RR_STOP_PROCESSING_AND_DEALLOCATE,
	RR_CONTINUE_PROCESSING
};

struct Address
{
	std::uint32_t host = 0;
	std::uint16_t port = 0;

	bool operator==(const Address& other) const = default;

	std::string toString() const;
};

struct Packet
{
	Address systemAddress;
	std::vector<unsigned char> data;
};

struct Statistics
{
	unsigned int messageSendBuffer[NUMBER_OF_PRIORITIES] = {};
	double bitsPerSecond = 0.0;
	float packetLoss = 0.0f;
	bool bandwidthExceeded = false;
};

class TransportPlugin
{
public:
	virtual ~TransportPlugin() = default;

	virtual void update(Transport* transport) {}
	virtual PluginReceiveResult onReceive(Transport* transport, Packet* packet) { return RR_CONTINUE_PROCESSING; }
	virtual void onDirectSend(const unsigned char* data, std::size_t length, const Address& address) {}
	virtual void onDirectReceive(const unsigned char* data, std::size_t length, const Address& address) {}
};

class Transport
{
	enum class State
	{
		Free,
		Connecting,
		Pending,
		Connected,
		Disconnecting
	};

	struct PingSample
	{
		unsigned short pingTime = 65535;
		std::uint32_t clockDifferential = 0;
	};

	static const int pingSampleCount = 5;

	struct QueuedMessage
	{
		_ENetPacket* packet;
		unsigned char channel;
	};

	struct Connection
	{
		State state = State::Free;
		_ENetPeer* peer = nullptr;
		Address address;
		bool transportConnected = false;
		bool closing = false;
		std::uint32_t stateTime = 0;
		std::uint32_t nextPingTime = 0;
		PingSample pings[pingSampleCount];
		int pingWriteIndex = 0;
		int lowestPing = 65535;
		std::vector<std::unique_ptr<Packet>> heldPackets;
		std::deque<QueuedMessage> sendQueues[NUMBER_OF_PRIORITIES];
		std::int64_t throughputCapCountdown = 0;
		std::uint32_t lastUpdateTime = 0;
		std::uint64_t bytesSent = 0;
		std::uint32_t bandwidthWindowStart = 0;
		std::uint32_t backlogStart = 0;
		Statistics statistics;
	};

	struct OutgoingMessage
	{
		_ENetPacket* packet = nullptr;
		PacketPriority priority = MEDIUM_PRIORITY;
		Address address;
		unsigned char channel = 0;
		bool broadcast = false;
		bool close = false;
		std::uint32_t releaseTime = 0;
	};

	mutable std::mutex mutex;
	std::condition_variable wakeThread;
	std::thread thread;
	bool stopThread;
	int threadSleepTime;

	_ENetHost* host;
	std::vector<Connection> connections;
	std::vector<Statistics> publishedStatistics;
	std::deque<OutgoingMessage> outgoing;
	std::deque<OutgoingMessage> delayed;
	std::deque<std::unique_ptr<Packet>> incoming;

	std::vector<TransportPlugin*> plugins;

	unsigned int maximumIncomingConnections;
	std::string incomingPassword;
	std::string outgoingPassword;

	int maxSendBPS;
	int minExtraPing;
	int extraPingVariance;
	std::minstd_rand random;

	Connection* findConnection(const Address& address);
	const Connection* findConnection(const Address& address) const;
	Connection& connectionFor(_ENetPeer* peer);
	unsigned int countConnected() const;

	void run();
	void processOutgoing(std::uint32_t now);
	void route(OutgoingMessage& message);
	void pump(Connection& connection, std::uint32_t now, bool flushAll);
	void handleConnect(_ENetPeer* peer, std::uint32_t now);
	void handleDisconnect(_ENetPeer* peer, std::uint32_t reason);
	void handleReceive(_ENetPeer* peer, _ENetPacket* enetPacket, std::uint32_t now);
	void handleSystemMessage(Connection& connection, const unsigned char* data, std::size_t length, std::uint32_t now);
	void accept(Connection& connection, std::uint32_t now);
	void disconnect(Connection& connection, std::uint32_t reason, bool later);
	void resetConnection(Connection& connection);
	void pushIncoming(Connection& connection, unsigned char id);
	void sendSystemMessage(Connection& connection, const BitStream& stream, bool reliable);
	void sendPings(std::uint32_t now);
	void expireConnections(std::uint32_t now);
	void updateStatistics(std::uint32_t now);
	void enqueue(OutgoingMessage message);
	void stop();

public:
	Transport();
	~Transport();

	Transport(const Transport&) = delete;
	Transport& operator=(const Transport&) = delete;

	bool startup(unsigned int maxConnections, int threadSleepTime, unsigned short port);
	void shutdown(unsigned int blockDuration);
	bool isActive() const;

	bool connect(const char* hostName, unsigned short port, const std::string& password);
	void closeConnection(const Address& address);

	void setMaximumIncomingConnections(unsigned int count);
	void setIncomingPassword(const std::string& password);
	std::vector<std::string> getLocalAddresses() const;

	void send(
		const BitStream& stream,
		PacketPriority priority,
		PacketReliability reliability,
		unsigned char orderingChannel,
		const Address& address,
		bool broadcast
	);
	void send(
		const unsigned char* data,
		std::size_t length,
		PacketPriority priority,
		PacketReliability reliability,
		unsigned char orderingChannel,
		const Address& address,
		bool broadcast
	);

	std::unique_ptr<Packet> receive();

	void attachPlugin(TransportPlugin* plugin);
	void detachPlugin(TransportPlugin* plugin);

	const Statistics* getStatistics(const Address& address);
	int getLastPing(const Address& address) const;
	int getAveragePing(const Address& address) const;
	int getLowestPing(const Address& address) const;
	int getMTUSize(const Address& address) const;

	void applyNetworkSimulator(int maxSendBPS, int minExtraPing, int extraPingVariance);

	std::thread::native_handle_type getThreadHandle() { return thread.native_handle(); }
};

} // namespace RBX::Network

#endif // NETWORK_TRANSPORT_H
