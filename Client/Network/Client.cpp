#include "network/Client.h"

#include "PacketIds.h"
#include "network/API.h"
#include "network/Player.h"
#include "network/Players.h"
#include "util/RunStateOwner.h"
#include "util/standardout.h"

#include <stdexcept>

namespace RBX::Network {

char sClient[] = "NetworkClient";

static Reflection::BoundFuncDesc<Client, void(std::string, int, int, int), 4> f_connect(
	&Client::connect,
	"Connect",
	"server",
	"serverPort",
	"clientPort",
	"threadSleepTime",
	30,
	Reflection::FunctionDescriptor::NeedTrustedCaller
);

static Reflection::BoundFuncDesc<Client, void(int), 1> f_disconnect(
	&Client::disconnect, "Disconnect", "blockDuration", 3000, Reflection::FunctionDescriptor::NeedTrustedCaller
);

Reflection::SignalDesc<Client, void(std::string, std::shared_ptr<Instance>)> Client::event_ConnectionAccepted(
	"ConnectionAccepted", "peer", "replicator"
);

Reflection::SignalDesc<Client, void(std::string)> Client::event_ConnectionRejected("ConnectionRejected", "peer");
Reflection::SignalDesc<Client, void(std::string, int)> Client::event_ConnectionFailed(
	"ConnectionFailed", "peer", "code"
);

void Client::disconnect(int blockDuration)
{
	removeAllChildren();

	transport->closeConnection(serverId);
	transport->shutdown(blockDuration);
}

void Client::onEvent(const ServiceProvider* source, Closing event)
{
	disconnect(3000);
}

Client::~Client()
{
	transport->closeConnection(serverId);
}

void Client::connect(std::string server, int serverPort, int clientPort, int threadSleepTime)
{
	if (!transport->startup(1, threadSleepTime, static_cast<unsigned short>(clientPort))) {
		throw std::runtime_error("Failed to start network client");
	}

	if (!transport->connect(server.c_str(), static_cast<unsigned short>(serverPort), API::version)) {
		throw std::runtime_error("Failed to connect to server");
	}

	StandardOut::singleton()->print(MESSAGE_INFO, "Connecting to %s:%d", server.c_str(), serverPort);

	updateNetworkSimulator();
}

bool Client::clientIsPresent(const Instance* context, bool testInDatamodel)
{
	const ServiceProvider* serviceProvider = ServiceProvider::findServiceProvider(context);
	return (serviceProvider ? serviceProvider->find<Client>() : nullptr) != nullptr;
}

void Client::onServiceProvider(const ServiceProvider* oldProvider, const ServiceProvider* newProvider)
{
	stopListening<ServiceProvider, Closing>(oldProvider, this);

	if (oldProvider) {
		RunService* runService = oldProvider->find<RunService>();
		if (runService) {
			runService->runDisabled = false;
		}

		disconnect(3000);

		Players* players = oldProvider->find<Players>();
		players->setConnection(nullptr);
	}

	Peer::onServiceProvider(oldProvider, newProvider);

	if (newProvider) {
		Players* players = newProvider->create<Players>();
		players->setConnection(transport.get());

		RunService* runService = newProvider->find<RunService>();
		if (runService) {
			runService->runDisabled = true;
		}
	}

	startListening<ServiceProvider, Closing>(newProvider, this);
}

Client::Client()
{
	setName(sClient);
	updateLogger();
}

PluginReceiveResult Client::onReceive(Transport* peer, Packet* packet)
{
	PluginReceiveResult result = Peer::onReceive(peer, packet);
	if (result != RR_CONTINUE_PROCESSING) {
		return result;
	}

	const Address& systemAddress = packet->systemAddress;

	switch (packet->data[0]) {
	case ID_CONNECTION_REQUEST_ACCEPTED:
		try {
			StandardOut::singleton()->print(
				MESSAGE_INFO, "Connection accepted from %s\n", systemAddress.toString().c_str()
			);

			serverId = systemAddress;

			std::shared_ptr<Replicator> proxy = Creatable<Instance>::create<Replicator>(systemAddress, transport.get());
			proxy->setParent(this);

			event_ConnectionAccepted.fire(this, systemAddress.toString(), proxy);
		}
		catch (std::exception& e) {
			StandardOut::singleton()->print(
				MESSAGE_ERROR, "Client::OnReceive packet %d: %s", packet->data[0], e.what()
			);
		}
		break;

	case ID_CONNECTION_ATTEMPT_FAILED:
	case ID_NO_FREE_INCOMING_CONNECTIONS:
		try {
			StandardOut::singleton()->print(
				MESSAGE_ERROR,
				"Failed to connect to %s. %s\n",
				systemAddress.toString().c_str(),
				messageIdToString(packet->data[0])
			);

			event_ConnectionFailed.fire(this, systemAddress.toString(), packet->data[0]);
		}
		catch (std::exception& e) {
			StandardOut::singleton()->print(
				MESSAGE_ERROR, "Client::OnReceive packet %d: %s", packet->data[0], e.what()
			);
		}
		break;

	case ID_INVALID_PASSWORD:
		try {
			StandardOut::singleton()->print(MESSAGE_ERROR, "Invalid version from %s", systemAddress.toString().c_str());

			event_ConnectionFailed.fire(this, systemAddress.toString(), packet->data[0]);
			event_ConnectionRejected.fire(this, systemAddress.toString());
		}
		catch (std::exception& e) {
			StandardOut::singleton()->print(
				MESSAGE_ERROR, "Client::OnReceive packet %d: %s", packet->data[0], e.what()
			);
		}
		break;

	case ID_DISCONNECTION_NOTIFICATION:
	case ID_CONNECTION_LOST:
		serverId = Address();
		break;
	}

	return RR_CONTINUE_PROCESSING;
}

} // namespace RBX::Network
