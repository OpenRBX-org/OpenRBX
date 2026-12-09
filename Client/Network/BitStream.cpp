#include "network/BitStream.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <stdexcept>

namespace RBX::Network {

BitStream::BitStream(std::size_t initialBytes) : numberOfBits(0), readPosition(0)
{
	bytes.reserve(initialBytes);
}

BitStream::BitStream(const unsigned char* data, std::size_t length)
	: bytes(data, data + length), numberOfBits(length * 8), readPosition(0)
{
}

void BitStream::reset()
{
	bytes.clear();
	numberOfBits = 0;
	readPosition = 0;
}

void BitStream::writeBits(std::uint64_t value, int count)
{
	while (count > 0) {
		std::size_t byteIndex = numberOfBits >> 3;
		if (byteIndex == bytes.size()) {
			bytes.push_back(0);
		}

		int freeBits = 8 - static_cast<int>(numberOfBits & 7);
		int n = std::min(freeBits, count);
		unsigned int chunk = static_cast<unsigned int>(value >> (count - n)) & ((1u << n) - 1);
		bytes[byteIndex] |= static_cast<unsigned char>(chunk << (freeBits - n));

		numberOfBits += n;
		count -= n;
	}
}

std::uint64_t BitStream::readBits(int count)
{
	if (static_cast<std::size_t>(count) > numberOfBits - readPosition) {
		throw std::runtime_error("Read past the end of a packet");
	}

	std::uint64_t value = 0;
	while (count > 0) {
		int availableBits = 8 - static_cast<int>(readPosition & 7);
		int n = std::min(availableBits, count);
		unsigned int chunk = (bytes[readPosition >> 3] >> (availableBits - n)) & ((1u << n) - 1);
		value = (value << n) | chunk;

		readPosition += n;
		count -= n;
	}

	return value;
}

void BitStream::ignoreBits(std::size_t count)
{
	if (count > numberOfBits - readPosition) {
		throw std::runtime_error("Read past the end of a packet");
	}

	readPosition += count;
}

void BitStream::write(float value)
{
	writeBits(std::bit_cast<std::uint32_t>(value), 32);
}

void BitStream::write(double value)
{
	writeBits(std::bit_cast<std::uint64_t>(value), 64);
}

void BitStream::read(float& value)
{
	value = std::bit_cast<float>(static_cast<std::uint32_t>(readBits(32)));
	if (std::isnan(value)) {
		value = 0.0f;
	}
}

void BitStream::read(double& value)
{
	value = std::bit_cast<double>(readBits(64));
	if (std::isnan(value)) {
		value = 0.0;
	}
}

void BitStream::readCompressed(int& value)
{
	int currentByte = 3;
	while (currentByte > 0) {
		if (readBits(1) == 0) {
			value = static_cast<int>(readBits((currentByte + 1) * 8));
			return;
		}
		--currentByte;
	}

	value = static_cast<int>(readBits(readBits(1) ? 4 : 8));
}

void BitStream::writeNormQuat(float w, float x, float y, float z)
{
	write(w < 0.0f);
	write(x < 0.0f);
	write(y < 0.0f);
	write(z < 0.0f);
	write(static_cast<unsigned short>(std::fabs(x) * 65535.0));
	write(static_cast<unsigned short>(std::fabs(y) * 65535.0));
	write(static_cast<unsigned short>(std::fabs(z) * 65535.0));
}

void BitStream::readNormQuat(float& w, float& x, float& y, float& z)
{
	bool wNegative;
	bool xNegative;
	bool yNegative;
	bool zNegative;
	unsigned short cx;
	unsigned short cy;
	unsigned short cz;

	read(wNegative);
	read(xNegative);
	read(yNegative);
	read(zNegative);
	read(cx);
	read(cy);
	read(cz);

	x = static_cast<float>(cx / 65535.0);
	y = static_cast<float>(cy / 65535.0);
	z = static_cast<float>(cz / 65535.0);
	if (xNegative) {
		x = -x;
	}
	if (yNegative) {
		y = -y;
	}
	if (zNegative) {
		z = -z;
	}

	float difference = static_cast<float>(1.0 - x * x - y * y - z * z);
	if (difference <= 0.0f) {
		w = 0.0f;
	}
	else {
		w = std::sqrt(difference);
		if (wNegative) {
			w = -w;
		}
	}
}

static void writeUnitFloat(BitStream& stream, float value)
{
	value = std::clamp(value, -1.0f, 1.0f);
	stream.write(static_cast<unsigned short>((value + 1.0f) * 32767.5f));
}

static float readUnitFloat(BitStream& stream)
{
	unsigned short value;
	stream.read(value);
	return static_cast<float>(value) / 32767.5f - 1.0f;
}

void BitStream::writeVector(float x, float y, float z)
{
	float magnitude = std::sqrt(x * x + y * y + z * z);
	write(magnitude);

	if (magnitude > 0.0f) {
		writeUnitFloat(*this, x / magnitude);
		writeUnitFloat(*this, y / magnitude);
		writeUnitFloat(*this, z / magnitude);
	}
}

void BitStream::readVector(float& x, float& y, float& z)
{
	float magnitude;
	read(magnitude);

	if (magnitude != 0.0f) {
		x = readUnitFloat(*this) * magnitude;
		y = readUnitFloat(*this) * magnitude;
		z = readUnitFloat(*this) * magnitude;
	}
	else {
		x = 0.0f;
		y = 0.0f;
		z = 0.0f;
	}
}

} // namespace RBX::Network
