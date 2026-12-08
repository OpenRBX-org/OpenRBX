#ifndef NETWORK_STREAMING_H
#define NETWORK_STREAMING_H

#include "network/BitStream.h"
#include "reflection/property.h"
#include "util/ContentProvider.h"
#include "util/Guid.h"
#include "v8datamodel/BrickColor.h"
#include "v8tree/Instance.h"

#include <G3D/Color3.h>
#include <G3D/CoordinateFrame.h>
#include <G3D/Vector3.h>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace RBX::Network {

void serializeEnum(const Reflection::ConstProperty& property, BitStream& bitStream);
void deserializeEnum(Reflection::Property& property, BitStream& bitStream);

BitStream& operator<<(BitStream& stream, int value);
BitStream& operator<<(BitStream& stream, unsigned int value);
BitStream& operator<<(BitStream& stream, unsigned char value);
BitStream& operator<<(BitStream& stream, bool value);
BitStream& operator<<(BitStream& stream, float value);
BitStream& operator<<(BitStream& stream, double value);
BitStream& operator<<(BitStream& stream, const std::string& value);
BitStream& operator<<(BitStream& stream, const G3D::Color3& value);
BitStream& operator<<(BitStream& stream, const G3D::Vector3& value);
BitStream& operator<<(BitStream& stream, BrickColor value);
BitStream& operator<<(BitStream& stream, const G3D::CoordinateFrame& cf);

template <class T>
BitStream& operator>>(BitStream& stream, T& value);

template <>
BitStream& operator>> <int>(BitStream& stream, int& value);
template <>
BitStream& operator>> <unsigned int>(BitStream& stream, unsigned int& value);
template <>
BitStream& operator>> <unsigned char>(BitStream& stream, unsigned char& value);
template <>
BitStream& operator>> <bool>(BitStream& stream, bool& value);
template <>
BitStream& operator>> <float>(BitStream& stream, float& value);
template <>
BitStream& operator>> <double>(BitStream& stream, double& value);
template <>
BitStream& operator>> <std::string>(BitStream& stream, std::string& value);
template <>
BitStream& operator>> <ContentId>(BitStream& stream, ContentId& value);
template <>
BitStream& operator>> <G3D::Color3>(BitStream& stream, G3D::Color3& value);
template <>
BitStream& operator>> <BrickColor>(BitStream& stream, BrickColor& value);
template <>
BitStream& operator>> <G3D::Vector3>(BitStream& stream, G3D::Vector3& value);
template <>
BitStream& operator>> <G3D::CoordinateFrame>(BitStream& stream, G3D::CoordinateFrame& value);

bool brickEq(float a, float b);
void writeBrickVector(BitStream& stream, const G3D::Vector3& value);
void readBrickVector(BitStream& stream, G3D::Vector3& value);

template <class T>
void serialize(const Reflection::ConstProperty& property, BitStream& bitStream)
{
	bitStream << property.getValue<T>();
}

template <class T>
void deserialize(Reflection::Property& property, BitStream& bitStream)
{
	T value;
	bitStream >> value;
	property.setValue(value);
}

void rationalize(G3D::CoordinateFrame& value);

template <>
void serialize<ContentId>(const Reflection::ConstProperty& property, BitStream& bitStream);
template <>
void serialize<BrickColor>(const Reflection::ConstProperty& property, BitStream& bitStream);
template <>
void deserialize<BrickColor>(Reflection::Property& property, BitStream& bitStream);
template <>
void deserialize<ContentId>(Reflection::Property& property, BitStream& bitStream);

class StringSender
{
	using Dictionary = std::map<std::string, unsigned char>;

	Dictionary dictionary;
	std::string strings[128];
	int nextIndex;

public:
	StringSender() : nextIndex(1) {}

	void serializeString(const Reflection::ConstProperty& property, BitStream& bitStream);
	void send(BitStream& stream, const std::string& value);
	bool trySend(BitStream& stream, const std::string& value);
};

class StringReceiver
{
	using Dictionary = std::map<unsigned char, std::string>;

	Dictionary dictionary;

public:
	void deserializeString(Reflection::Property& property, BitStream& bitStream);
	void receive(BitStream& stream, std::string& value);

	void receive(BitStream& stream, const Name*& value)
	{
		std::string s;
		receive(stream, s);
		value = &Name::declare(s.c_str(), -1);
	}
};

class SharedStringDictionary : public StringSender, public StringReceiver
{
public:
	SharedStringDictionary() = default;
	SharedStringDictionary(const SharedStringDictionary&) = delete;
	SharedStringDictionary& operator=(const SharedStringDictionary&) = delete;
};

class IdSerializer : public Instance
{
	SharedStringDictionary scopeNames;

protected:
	struct WaitItem
	{
		const Reflection::RefPropertyDescriptor* desc;
		std::shared_ptr<Instance> instance;
	};

	using WaitItemMap = std::map<Guid::Data, std::vector<WaitItem>>;

	WaitItemMap waitItems;

	static void setRefValue(WaitItem& wi, Instance* instance);

public:
	IdSerializer() {}

	void serializeId(BitStream& stream, const Instance* instance);
	bool trySerializeId(BitStream& stream, const Instance* instance);
	void deserializeId(BitStream& stream, Guid::Data& id);
	void resolvePendingReferences(Instance* instance, Guid::Data id);
	bool deserializeInstanceRef(BitStream& stream, Instance*& instance, Guid::Data& id);
	unsigned int numWaitingRefs() const { return waitItems.size(); }
	void serializeRef(const Reflection::ConstProperty& property, BitStream& bitStream);
	void deserializeRef(Reflection::Property& property, BitStream& bitStream);
};

} // namespace RBX::Network

#endif // NETWORK_STREAMING_H
