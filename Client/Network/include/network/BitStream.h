#ifndef NETWORK_BITSTREAM_H
#define NETWORK_BITSTREAM_H

#include <cstddef>
#include <cstdint>
#include <vector>

namespace RBX::Network {

class BitStream
{
	std::vector<unsigned char> bytes;
	std::size_t numberOfBits;
	std::size_t readPosition;

public:
	BitStream() : numberOfBits(0), readPosition(0) {}
	explicit BitStream(std::size_t initialBytes);
	BitStream(const unsigned char* data, std::size_t length);

	void reset();

	void writeBits(std::uint64_t value, int count);
	std::uint64_t readBits(int count);
	void ignoreBits(std::size_t count);

	void write0() { writeBits(0, 1); }
	void write1() { writeBits(1, 1); }

	void write(bool value) { writeBits(value ? 1 : 0, 1); }
	void write(unsigned char value) { writeBits(value, 8); }
	void write(unsigned short value) { writeBits(value, 16); }
	void write(int value) { writeBits(static_cast<std::uint32_t>(value), 32); }
	void write(unsigned int value) { writeBits(value, 32); }
	void write(float value);
	void write(double value);

	void read(bool& value) { value = readBits(1) != 0; }
	void read(unsigned char& value) { value = static_cast<unsigned char>(readBits(8)); }
	void read(unsigned short& value) { value = static_cast<unsigned short>(readBits(16)); }
	void read(int& value) { value = static_cast<int>(static_cast<std::uint32_t>(readBits(32))); }
	void read(unsigned int& value) { value = static_cast<unsigned int>(readBits(32)); }
	void read(float& value);
	void read(double& value);

	void readCompressed(int& value);

	void writeNormQuat(float w, float x, float y, float z);
	void readNormQuat(float& w, float& x, float& y, float& z);

	void writeVector(float x, float y, float z);
	void readVector(float& x, float& y, float& z);

	const unsigned char* getData() const { return bytes.data(); }
	int getNumberOfBitsUsed() const { return static_cast<int>(numberOfBits); }
	int getNumberOfBytesUsed() const { return static_cast<int>((numberOfBits + 7) >> 3); }
	int getReadOffset() const { return static_cast<int>(readPosition); }
};

} // namespace RBX::Network

#endif // NETWORK_BITSTREAM_H
