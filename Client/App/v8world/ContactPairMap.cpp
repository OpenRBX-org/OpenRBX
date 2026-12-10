#include "v8world/ContactPairMap.h"

#include "util/Prefetch.h"

#include <cstdint>
#include <functional>
#include <utility>

namespace RBX {

void ContactPairMap::order(Primitive*& p0, Primitive*& p1)
{
	if (std::less<Primitive*>()(p1, p0)) {
		std::swap(p0, p1);
	}
}

size_t ContactPairMap::hash(Primitive* p0, Primitive* p1)
{
	uint64_t h = (uint64_t) (uintptr_t) p0 * 0x9e3779b97f4a7c15ull ^ (uint64_t) (uintptr_t) p1 * 0xc2b2ae3d27d4eb4full;

	return (size_t) (h ^ (h >> 32));
}

Contact* ContactPairMap::find(Primitive* p0, Primitive* p1) const
{
	if (slots.empty()) {
		return nullptr;
	}

	order(p0, p1);

	size_t mask = slots.size() - 1;

	for (size_t i = hash(p0, p1) & mask;; i = (i + 1) & mask) {
		const Slot& slot = slots[i];

		if (slot.p0 == nullptr) {
			return nullptr;
		}

		if (slot.p0 == p0 && slot.p1 == p1) {
			return slot.contact;
		}
	}
}

void ContactPairMap::prefetch(Primitive* p0, Primitive* p1) const
{
	if (slots.empty()) {
		return;
	}

	order(p0, p1);

	RBX::prefetch(&slots[hash(p0, p1) & (slots.size() - 1)]);
}

void ContactPairMap::insert(Primitive* p0, Primitive* p1, Contact* contact)
{
	if ((count + 1) * 2 > (int) slots.size()) {
		grow();
	}

	order(p0, p1);

	size_t mask = slots.size() - 1;
	size_t i = hash(p0, p1) & mask;

	while (slots[i].p0 != nullptr) {
		if (slots[i].p0 == p0 && slots[i].p1 == p1) {
			return;
		}

		i = (i + 1) & mask;
	}

	slots[i] = {p0, p1, contact};
	count++;
}

void ContactPairMap::erase(Primitive* p0, Primitive* p1)
{
	if (slots.empty()) {
		return;
	}

	order(p0, p1);

	size_t mask = slots.size() - 1;
	size_t i = hash(p0, p1) & mask;

	while (slots[i].p0 != p0 || slots[i].p1 != p1) {
		if (slots[i].p0 == nullptr) {
			return;
		}

		i = (i + 1) & mask;
	}

	for (size_t j = (i + 1) & mask; slots[j].p0 != nullptr; j = (j + 1) & mask) {
		size_t home = hash(slots[j].p0, slots[j].p1) & mask;

		if (((j - home) & mask) >= ((j - i) & mask)) {
			slots[i] = slots[j];
			i = j;
		}
	}

	slots[i].p0 = nullptr;
	count--;
}

void ContactPairMap::grow()
{
	std::vector<Slot> old;

	old.swap(slots);
	slots.assign(old.size() < 64 ? 64 : old.size() * 2, Slot{nullptr, nullptr, nullptr});
	count = 0;

	for (const Slot& slot : old) {
		if (slot.p0 != nullptr) {
			insert(slot.p0, slot.p1, slot.contact);
		}
	}
}

} // namespace RBX
