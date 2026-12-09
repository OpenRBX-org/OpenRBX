#include "network/Streaming.h"

#include "util/Math.h"
#include "util/Quaternion.h"
#include "v8tree/Instance.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <stdexcept>

namespace RBX::Network {

const float brickEpsilon = 0.0005f;

void serializeEnum(const Reflection::ConstProperty& property, BitStream& bitStream)
{
	const Reflection::EnumPropertyDescriptor& descriptor =
		static_cast<const Reflection::EnumPropertyDescriptor&>(property.getDescriptor());
	unsigned int value = descriptor.getIndexValue(property.getInstance());

	bitStream.writeBits(value, descriptor.enumDescriptor.getEnumCountMSB() + 1);
}

void deserializeEnum(Reflection::Property& property, BitStream& bitStream)
{
	const Reflection::EnumPropertyDescriptor& descriptor =
		static_cast<const Reflection::EnumPropertyDescriptor&>(property.getDescriptor());
	unsigned int value = static_cast<unsigned int>(bitStream.readBits(descriptor.enumDescriptor.getEnumCountMSB() + 1));

	descriptor.setIndexValue(property.getInstance(), value);
}

BitStream& operator<<(BitStream& stream, bool value)
{
	stream.write(value);
	return stream;
}

template <>
BitStream& operator>> <bool>(BitStream& stream, bool& value)
{
	stream.read(value);
	return stream;
}

bool brickEq(float a, float b)
{
	return a == b || fabsf(a - b) <= brickEpsilon;
}

static bool isBrickLocation(const G3D::Vector3& v, short& x, unsigned short& y, short& z)
{
	if (v.x >= 512.0f) {
		return false;
	}
	if (v.x <= -512.0f) {
		return false;
	}
	if (v.z >= 512.0f) {
		return false;
	}
	if (v.z <= -512.0f) {
		return false;
	}
	if (v.y >= 204.8f) {
		return false;
	}
	if (v.y < 0.0f) {
		return false;
	}

	float dx = v.x * 2.0;
	x = (short) dx;
	if (x != dx) {
		return false;
	}

	float dz = v.z * 2.0;
	z = (short) dz;
	if (z != dz) {
		return false;
	}

	float dy = v.y * 10.0;
	y = (unsigned short) dy;
	return brickEq(y, dy) ? true : false;
}

BitStream& operator<<(BitStream& stream, int value)
{
	stream.write(value);
	return stream;
}

BitStream& operator<<(BitStream& stream, unsigned int value)
{
	stream.write(value);
	return stream;
}

template <>
BitStream& operator>> <int>(BitStream& stream, int& value)
{
	stream.read(value);
	return stream;
}

template <>
BitStream& operator>> <unsigned int>(BitStream& stream, unsigned int& value)
{
	stream.read(value);
	return stream;
}

BitStream& operator<<(BitStream& stream, unsigned char value)
{
	stream.write(value);
	return stream;
}

template <>
BitStream& operator>> <unsigned char>(BitStream& stream, unsigned char& value)
{
	stream.read(value);
	return stream;
}

BitStream& operator<<(BitStream& stream, float value)
{
	stream.write(value);
	return stream;
}

template <>
BitStream& operator>> <float>(BitStream& stream, float& value)
{
	stream.read(value);
	return stream;
}

BitStream& operator<<(BitStream& stream, double value)
{
	stream.write(value);
	return stream;
}

template <>
BitStream& operator>> <double>(BitStream& stream, double& value)
{
	stream.read(value);
	return stream;
}

BitStream& operator<<(BitStream& stream, const std::string& value)
{
	stream.write(static_cast<int>(value.size()));

	for (char c : value) {
		stream.write(static_cast<unsigned char>(c));
	}
	return stream;
}

template <>
BitStream& operator>> <std::string>(BitStream& stream, std::string& value)
{
	int size;

	stream.read(size);

	if (size < 0 || size > (stream.getNumberOfBitsUsed() - stream.getReadOffset()) / 8) {
		throw std::runtime_error("Invalid string length in packet");
	}

	value.resize(size);
	for (char& c : value) {
		c = static_cast<char>(stream.readBits(8));
	}
	return stream;
}

template <>
BitStream& operator>> <ContentId>(BitStream& stream, ContentId& value)
{
	std::string text;
	stream >> text;
	value = ContentId(text);
	return stream;
}

BitStream& operator<<(BitStream& stream, const G3D::Color3& value)
{
	stream << value.r;
	stream << value.g;
	stream << value.b;

	return stream;
}

BitStream& operator<<(BitStream& stream, const G3D::Vector3& value)
{
	stream << value.x;
	stream << value.y;
	stream << value.z;

	return stream;
}

void writeBrickVector(BitStream& stream, const G3D::Vector3& value)
{
	short x;
	unsigned short y;
	short z;

	if (isBrickLocation(value, x, y, z)) {
		stream.write1();
		stream.writeBits(x, 11);
		stream.writeBits(y, 11);
		stream.writeBits(z, 11);
	}
	else {
		stream.write0();
		stream << value.x;
		stream << value.y;
		stream << value.z;
	}
}

void readBrickVector(BitStream& stream, G3D::Vector3& value)
{
	bool isBrickLocation;
	stream >> isBrickLocation;

	if (isBrickLocation) {
		int x = static_cast<int>(stream.readBits(11));
		int y = static_cast<int>(stream.readBits(11));
		int z = static_cast<int>(stream.readBits(11));

		if (x & 0x400) {
			x |= 0xfffffc00;
		}
		if (z & 0x400) {
			z |= 0xfffffc00;
		}

		value.x = (short) x * 0.5;
		value.y = (unsigned short) y / 10.0;
		value.z = (short) z * 0.5;
	}
	else {
		stream >> value.x;
		stream >> value.y;
		stream >> value.z;
	}
}

template <>
BitStream& operator>> <G3D::Color3>(BitStream& stream, G3D::Color3& value)
{
	stream >> value.r;
	stream >> value.g;
	stream >> value.b;

	return stream;
}

void rationalize(G3D::CoordinateFrame& value)
{
	if (!value.translation.isFinite()) {
		value.translation = G3D::Vector3(0.0f, -1e6f, 0.0f);
	}
	else {
		G3D::Vector3 translation =
			G3D::Vector3(-1e6f, -1e6f, -1e6f).clamp(value.translation, G3D::Vector3(1e6f, 1e6f, 1e6f));
		value.translation = translation;
	}
}

BitStream& operator<<(BitStream& stream, const G3D::CoordinateFrame& cf)
{
	G3D::CoordinateFrame value = cf;
	rationalize(value);

	writeBrickVector(stream, value.translation);

	bool isAxisAligned = Math::isAxisAligned(value.rotation);
	stream << isAxisAligned;

	if (isAxisAligned) {
		int orientId = Math::getOrientId(value.rotation);
		stream.writeBits(orientId, 6);
	}
	else {
		Quaternion q(value.rotation);
		stream.writeNormQuat(q.w, q.x, q.y, q.z);
	}

	return stream;
}

template <>
BitStream& operator>> <G3D::CoordinateFrame>(BitStream& stream, G3D::CoordinateFrame& value)
{
	readBrickVector(stream, value.translation);

	bool isAxisAligned;
	stream >> isAxisAligned;

	if (isAxisAligned) {
		int orientId = static_cast<int>(stream.readBits(6));
		if (orientId >= 36 || orientId / 6 % 3 == orientId % 6 % 3) {
			throw std::runtime_error("Bad orientation");
		}
		Math::idToMatrix3(orientId, value.rotation);
	}
	else {
		Quaternion q(0.0f, 0.0f, 0.0f, 1.0f);
		stream.readNormQuat(q.w, q.x, q.y, q.z);
		q.toRotationMatrix(value.rotation);
		Math::orthonormalizeIfNecessary(value.rotation);
	}

	rationalize(value);

	return stream;
}

template <>
BitStream& operator>> <G3D::Vector3>(BitStream& stream, G3D::Vector3& value)
{
	stream >> value.x;
	stream >> value.y;
	stream >> value.z;

	return stream;
}

template <>
void serialize<ContentId>(const Reflection::ConstProperty& property, BitStream& bitStream)
{
	bitStream << property.getStringValue();
}

template <>
void deserialize<ContentId>(Reflection::Property& property, BitStream& bitStream)
{
	std::string value;
	bitStream >> value;
	property.setStringValue(value);
}

void IdSerializer::setRefValue(WaitItem& wi, Instance* instance)
{
	wi.desc->setRefValue(wi.instance.get(), instance);
}

BitStream& operator<<(BitStream& stream, BrickColor value)
{
	unsigned int i = value.getClosestPaletteIndex();
	stream.writeBits(i, 5);
	return stream;
}

template <>
BitStream& operator>> <BrickColor>(BitStream& stream, BrickColor& value)
{
	unsigned int i = static_cast<unsigned int>(stream.readBits(5));
	value = BrickColor::colorPalette()[i];
	return stream;
}

template <>
void serialize<BrickColor>(const Reflection::ConstProperty& property, BitStream& bitStream)
{
	bitStream << property.getValue<BrickColor>();
}

template <>
void deserialize<BrickColor>(Reflection::Property& property, BitStream& bitStream)
{
	BrickColor c;
	bitStream >> c;
	property.setValue(c);
}

bool StringSender::trySend(BitStream& stream, const std::string& value)
{
	if (value == "") {
		stream << (unsigned char) 0;
		return true;
	}

	Dictionary::const_iterator iter = dictionary.find(value);
	if (iter == dictionary.end()) {
		return false;
	}

	stream << iter->second;
	return true;
}

void StringReceiver::receive(BitStream& stream, std::string& value)
{
	unsigned char id;
	stream >> id;

	if (id == 0) {
		value.clear();
	}
	else if (id & 0x80) {
		stream >> value;
		dictionary[id & 0x7f] = value;
	}
	else {
		value = dictionary[id];
	}
}

static bool isScopeName(const std::string& scope)
{
	return scope.size() == 35 && scope.starts_with("RBX") && std::all_of(scope.begin() + 3, scope.end(), [](char c) {
			   return std::isxdigit(static_cast<unsigned char>(c));
		   });
}

void IdSerializer::deserializeId(BitStream& stream, Guid::Data& id)
{
	std::string scope;
	scopeNames.receive(stream, scope);

	if (scope.empty()) {
		id.scope = &Name::getNullName();
		id.index = 0;
		return;
	}

	if (!isScopeName(scope)) {
		throw std::runtime_error("Replication: Bad scope name");
	}

	id.scope = &Name::declare(scope.c_str(), -1);
	id.index = static_cast<int>(stream.readBits(24));
}

void StringSender::send(BitStream& stream, const std::string& value)
{
	if (value == "") {
		stream << (unsigned char) 0;
		return;
	}

	std::pair<Dictionary::iterator, bool> pair = dictionary.insert(Dictionary::value_type(value, nextIndex));
	if (!pair.second) {
		stream << pair.first->second;
		return;
	}

	dictionary.erase(strings[nextIndex]);
	strings[nextIndex] = value;

	unsigned char id = nextIndex;
	stream << (unsigned char) (id | 0x80);
	stream << value;

	nextIndex = nextIndex % 127;
	nextIndex++;
}

void StringReceiver::deserializeString(Reflection::Property& property, BitStream& bitStream)
{
	std::string value;
	receive(bitStream, value);

	Instance* instance = static_cast<Instance*>(property.getInstance());
	const Reflection::PropertyDescriptor& descriptor = property.getDescriptor();

	descriptor.setStringValue(instance, value);
}

void StringSender::serializeString(const Reflection::ConstProperty& property, BitStream& bitStream)
{
	const Instance* instance = static_cast<const Instance*>(property.getInstance());
	const Reflection::PropertyDescriptor& descriptor = property.getDescriptor();

	std::string value = descriptor.getStringValue(instance);
	send(bitStream, value);
}

void IdSerializer::serializeId(BitStream& stream, const Instance* instance)
{
	if (instance) {
		Guid::Data id;
		instance->getGuid().extract(id);
		scopeNames.send(stream, id.scope->toString());

		stream.writeBits(id.index, 24);
	}
	else {
		scopeNames.send(stream, Name::getNullName().toString());
	}
}

bool IdSerializer::deserializeInstanceRef(BitStream& stream, Instance*& instance, Guid::Data& id)
{
	deserializeId(stream, id);
	return Instance::lookupByGuid(id, instance);
}

void IdSerializer::serializeRef(const Reflection::ConstProperty& property, BitStream& bitStream)
{
	const Reflection::RefPropertyDescriptor& desc =
		static_cast<const Reflection::RefPropertyDescriptor&>(property.getDescriptor());

	serializeId(bitStream, static_cast<const Instance*>(desc.getRefValue(property.getInstance())));
}

bool IdSerializer::trySerializeId(BitStream& stream, const Instance* instance)
{
	if (instance) {
		Guid::Data id;
		instance->getGuid().extract(id);
		if (!scopeNames.trySend(stream, id.scope->toString())) {
			return false;
		}

		stream.writeBits(id.index, 24);
	}
	else {
		scopeNames.send(stream, Name::getNullName().toString());
	}

	return true;
}

void IdSerializer::resolvePendingReferences(Instance* instance, Guid::Data id)
{
	WaitItemMap::iterator iter = waitItems.find(id);
	if (iter != waitItems.end()) {
		std::for_each(iter->second.begin(), iter->second.end(), [instance](WaitItem& wi) {
			setRefValue(wi, instance);
		});
		waitItems.erase(iter);
	}
}

void IdSerializer::deserializeRef(Reflection::Property& property, BitStream& bitStream)
{
	Instance* owner = static_cast<Instance*>(property.getInstance());
	const Reflection::RefPropertyDescriptor& desc =
		static_cast<const Reflection::RefPropertyDescriptor&>(property.getDescriptor());

	Guid::Data id;
	deserializeId(bitStream, id);

	Instance* instance;
	if (Instance::lookupByGuid(id, instance)) {
		desc.setRefValue(owner, instance);
	}
	else {
		WaitItem item = {&desc, shared_from(owner)};
		waitItems[id].push_back(item);
	}
}

} // namespace RBX::Network
