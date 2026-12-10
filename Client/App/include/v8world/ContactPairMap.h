#ifndef V8WORLD_CONTACTPAIRMAP_H
#define V8WORLD_CONTACTPAIRMAP_H

#include <cstddef>
#include <vector>

namespace RBX {

class Contact;
class Primitive;

class ContactPairMap
{
public:
	ContactPairMap() : count(0) {}

	Contact* find(Primitive* p0, Primitive* p1) const;
	void prefetch(Primitive* p0, Primitive* p1) const;
	void insert(Primitive* p0, Primitive* p1, Contact* contact);
	void erase(Primitive* p0, Primitive* p1);

private:
	struct Slot
	{
		Primitive* p0;
		Primitive* p1;
		Contact* contact;
	};

	static void order(Primitive*& p0, Primitive*& p1);
	static size_t hash(Primitive* p0, Primitive* p1);

	void grow();

	std::vector<Slot> slots;
	int count;
};

} // namespace RBX

#endif // V8WORLD_CONTACTPAIRMAP_H
