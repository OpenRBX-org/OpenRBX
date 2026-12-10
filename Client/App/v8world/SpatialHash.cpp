#include "v8world/SpatialHash.h"

#include "util/Prefetch.h"
#include "util/WorkerPool.h"
#include "util/standardout.h"
#include "v8kernel/Body.h"
#include "v8world/Assembly2.h"
#include "v8world/Contact.h"
#include "v8world/Primitive.h"
#include "v8world/World.h"

#include <G3D/AABox.h>
#include <G3D/CollisionDetection.h>
#include <G3D/Ray.h>
#include <algorithm>
#include <cstdlib>

namespace RBX {

Vector3int32 SpatialHash::realToHashGrid(const Vector3& realPoint)
{
	Vector3 gridPoint = realPoint * hashGridRecip();

	return Vector3int32::floor(gridPoint);
}

Extents SpatialHash::hashGridToRealExtents(const Vector3& hashGrid)
{
	return Extents(
		hashGrid * hashGridSize(), Vector3(hashGrid.x + 1.0f, hashGrid.y + 1.0f, hashGrid.z + 1.0f) * hashGridSize()
	);
}

void SpatialHash::computeMinMax(const Extents& extents, Vector3int32& min, Vector3int32& max)
{
	min = realToHashGrid(extents.min());
	max = realToHashGrid(extents.max());
}

void SpatialHash::removeNodeFromPrimitive(SpatialNode* remove)
{
	SpatialNode* next = remove->nextPrimitiveLink;
	SpatialNode* prev = remove->prevPrimitiveLink;

	if (next != nullptr) {
		next->prevPrimitiveLink = prev;
	}

	if (prev != nullptr) {
		prev->nextPrimitiveLink = next;
	}
	else {
		remove->primitive->spatialNodes = next;
	}
}

bool SpatialHash::getNextGrid(Vector3int32& grid, const G3D::Ray& unitRay, float maxDistance)
{
	Vector3int32 low;
	Vector3int32 high;

	for (int a = 0; a < 3; a++) {
		low[a] = unitRay.direction[a] < 0.0f ? -1 : 0;
		high[a] = unitRay.direction[a] > 0.0f ? 1 : 0;
	}

	Vector3 gridF = grid.toVector3();

	float maxCheck = maxDistance + 2.0f * hashGridSize();

	float maxDistanceSquared = maxCheck * maxCheck;

	for (int nz = 1; nz <= 3; nz++) {
		for (int i = low.x; i <= high.x; i++) {
			for (int j = low.y; j <= high.y; j++) {
				for (int k = low.z; k <= high.z; k++) {
					if (abs(i) + abs(j) + abs(k) == nz) {
						Vector3 offset((float) i, (float) j, (float) k);

						Extents extents = hashGridToRealExtents(gridF + offset);

						G3D::AABox box(extents.min(), extents.max());

						Vector3 location;

						if (G3D::CollisionDetection::collisionLocationForMovingPointFixedAABox(
								unitRay.origin, unitRay.direction, box, location
							)) {
							if ((location - unitRay.origin).squaredLength() < maxDistanceSquared) {
								grid = Vector3int32::floor(gridF + offset);

								return true;
							}
						}
					}
				}
			}
		}
	}

	return false;
}

void SpatialHash::removeNodeFromHash(SpatialNode* remove)
{
	Bucket& bucket = buckets[remove->hashId];

	Bucket::iterator it = bucket.begin();

	while (it->node != remove) {
		++it;
	}

	bucket.erase(it);
}

int SpatialHash::getHash(const Vector3int32& grid)
{
	return (grid.x * -2979 ^ grid.y * 16543 ^ grid.z * -73) & (numBuckets() - 1);
}

SpatialNode* SpatialHash::findNode(Primitive* p, const Vector3int32& grid)
{
	const Bucket& bucket = buckets[getHash(grid)];

	Bucket::const_iterator it = bucket.begin();

	while (it->primitive != p || it->gridId != grid) {
		++it;
	}

	return it->node;
}

bool SpatialHash::shareCommonGrid(const SpatialNode* nodes, const Primitive* other)
{
	const Vector3int32& min = other->oldSpatialMin;
	const Vector3int32& max = other->oldSpatialMax;

	for (const SpatialNode* node = nodes; node != nullptr; node = node->nextPrimitiveLink) {
		const Vector3int32& grid = node->gridId;

		if (grid.x >= min.x && grid.x <= max.x && grid.y >= min.y && grid.y <= max.y && grid.z >= min.z &&
			grid.z <= max.z) {
			return true;
		}
	}

	return false;
}

void SpatialHash::prefetchExtents(const Bucket& bucket)
{
	for (const BucketEntry& entry : bucket) {
		prefetch(&entry.primitive->oldSpatialMin);
		prefetch(&entry.primitive->oldSpatialMax.z);
	}
}

void SpatialHash::returnNode(SpatialNode* node)
{
	node->nextHashLink = extraNodes;
	nodesOut--;
	extraNodes = node;
}

void SpatialHash::destroyNode(SpatialNode* destroy)
{
	removeNodeFromPrimitive(destroy);

	removeNodeFromHash(destroy);

	Vector3int32 destroyGrid = destroy->gridId;

	const Bucket& bucket = buckets[destroy->hashId];

	prefetchExtents(bucket);

	for (size_t i = bucket.size(); i-- > 0;) {
		const BucketEntry& entry = bucket[i];

		if (entry.gridId == destroyGrid) {
			Primitive* me = destroy->primitive;

			if (!shareCommonGrid(me->spatialNodes, entry.primitive)) {
				addPairEvent(me, entry.primitive, true);
			}
		}
	}

	returnNode(destroy);
}

SpatialNode* SpatialHash::newNode()
{
	nodesOut++;

	if (extraNodes != nullptr) {
		SpatialNode* node = extraNodes;

		extraNodes = node->nextHashLink;

		return node;
	}

	return new SpatialNode();
}

void SpatialHash::insertNodeToPrimitive(SpatialNode* node, Primitive* p, const Vector3int32& grid, int hash)
{
	node->primitive = p;
	node->gridId = grid;
	node->hashId = hash;

	SpatialNode* first = p->spatialNodes;

	p->spatialNodes = node;

	node->nextPrimitiveLink = first;
	node->prevPrimitiveLink = nullptr;

	if (first != nullptr) {
		first->prevPrimitiveLink = node;
	}
}

void SpatialHash::addNode(Primitive* p, const Vector3int32& grid)
{
	int hash = getHash(grid);

	SpatialNode* node = newNode();
	SpatialNode* previous = p->spatialNodes;

	insertNodeToPrimitive(node, p, grid, hash);

	Bucket& bucket = buckets[hash];

	prefetchExtents(bucket);

	for (size_t i = bucket.size(); i-- > 0;) {
		const BucketEntry& entry = bucket[i];

		if (entry.primitive != p && entry.gridId == grid) {
			if (!shareCommonGrid(previous, entry.primitive)) {
				addPairEvent(p, entry.primitive, false);
			}
		}
	}

	bucket.push_back({p, node, grid});

	maxBucket = std::max(maxBucket, (int) bucket.size());
}

void SpatialHash::onPrimitiveAdded(Primitive* p)
{
	Vector3int32 newMin;
	Vector3int32 newMax;

	const Extents& extents = p->getFastFuzzyExtents();

	computeMinMax(extents, newMin, newMax);

	p->oldSpatialMin = newMin;
	p->oldSpatialMax = newMax;

	for (int i = newMin.x; i <= newMax.x; i++) {
		for (int j = newMin.y; j <= newMax.y; j++) {
			for (int k = newMin.z; k <= newMax.z; k++) {
				addNode(p, Vector3int32(i, j, k));
			}
		}
	}

	flushPairEvents();
}

void SpatialHash::changeMinMax(Primitive* p, const Extents& change, const Extents& oldBox, const Extents& newBox)
{
	Vector3int32 min = Vector3int32::floor(change.min());
	Vector3int32 max = Vector3int32::floor(change.max());

	for (int i = min.x; i <= max.x; i++) {
		for (int j = min.y; j <= max.y; j++) {
			for (int k = min.z; k <= max.z; k++) {
				bool inNew = newBox.contains(Vector3((float) i, (float) j, (float) k));
				bool inOld = oldBox.contains(Vector3((float) i, (float) j, (float) k));

				if (inNew) {
					if (!inOld) {
						addNode(p, Vector3int32(i, j, k));
					}
				}
				else if (inOld) {
					SpatialNode* node = findNode(p, Vector3int32(i, j, k));

					destroyNode(node);
				}
			}
		}
	}
}

void SpatialHash::primitiveExtentsChanged(Primitive* p)
{
	Vector3int32 newMin;
	Vector3int32 newMax;

	const Extents& extents = p->getFastFuzzyExtents();

	computeMinMax(extents, newMin, newMax);

	if (newMin != p->oldSpatialMin || newMax != p->oldSpatialMax) {
		Extents newBox(newMin, newMax);
		Extents oldBox(p->oldSpatialMin, p->oldSpatialMax);

		if (newBox.overlapsOrTouches(oldBox)) {
			Extents unionBox = newBox;
			unionBox.unionWith(oldBox);

			changeMinMax(p, unionBox, oldBox, newBox);
		}
		else {
			changeMinMax(p, oldBox, oldBox, newBox);
			changeMinMax(p, newBox, oldBox, newBox);
		}

		p->oldSpatialMin = newMin;
		p->oldSpatialMax = newMax;

		flushPairEvents();
	}
}

void SpatialHash::onPrimitiveRemoved(Primitive* p)
{
	while (p->spatialNodes != nullptr) {
		destroyNode(p->spatialNodes);
	}

	flushPairEvents();
}

void SpatialHash::addPairEvent(Primitive* p0, Primitive* p1, bool release)
{
	pairEvents.push_back({p0, p1, release});

	Primitive::prefetchContact(p0, p1);

	prefetch(&p1->contacts);
	prefetch(&p1->world);
	prefetch(&p1->geometry);
}

void SpatialHash::flushPairEvents()
{
	for (const PairEvent& event : pairEvents) {
		if (event.release) {
			prefetch(Primitive::getContact(event.p0, event.p1), sizeof(BlockBlockContact));
		}
		else {
			prefetch(event.p1->contacts.first, sizeof(Edge));
			prefetch(event.p1->geometry);
		}
	}

	for (const PairEvent& event : pairEvents) {
		if (event.release) {
			if (const Contact* contact = Primitive::getContact(event.p0, event.p1)) {
				for (const Primitive* p : {event.p0, event.p1}) {
					prefetch(contact->getPrev(p));
					prefetch(contact->getNext(p));
				}
			}
		}
	}

	for (const PairEvent& event : pairEvents) {
		if (event.release) {
			contactManager->onReleasePair(event.p0, event.p1);
		}
		else {
			contactManager->onNewPair(event.p0, event.p1);
		}
	}

	pairEvents.clear();
}

void SpatialHash::onPrimitiveExtentsChanged(Primitive* p)
{
	primitiveExtentsChanged(p);
}

void SpatialHash::onAllPrimitivesMoved()
{
	const G3D::Array<Primitive*>& primitives = world->getPrimitives();

	WorkerPool& pool = WorkerPool::singleton();

	int numPrimitives = primitives.size();

	if (pool.getNumThreads() > 1 && numPrimitives >= 256) {
		static std::vector<char> moved;

		moved.resize(numPrimitives);

		auto checkMoved = [&primitives](int begin, int end) {
			for (int i = begin; i < end; i++) {
				Primitive* p = primitives[i];

				if (p->getAssembly()->getSleepStatus() != Sim::AWAKE) {
					moved[i] = false;
				}
				else if (!p->getBody()->hasCurrentPV()) {
					moved[i] = true;
				}
				else {
					Vector3int32 newMin;
					Vector3int32 newMax;

					computeMinMax(p->getFastFuzzyExtents(), newMin, newMax);

					moved[i] = newMin != p->oldSpatialMin || newMax != p->oldSpatialMax;
				}
			}
		};

		pool.parallelFor(numPrimitives, std::max(64, numPrimitives / (pool.getNumThreads() * 8)), checkMoved);

		for (int i = 0; i < numPrimitives; i++) {
			if (moved[i]) {
				Primitive* p = primitives[i];

				if (p->getAssembly()->getSleepStatus() == Sim::AWAKE) {
					primitiveExtentsChanged(p);
				}
			}
		}

		return;
	}

	for (int i = 0; i < primitives.size(); i++) {
		Primitive* p = primitives[i];

		Assembly* a = p->getAssembly();

		if (a->getSleepStatus() == Sim::AWAKE) {
			primitiveExtentsChanged(p);
		}
	}
}

void SpatialHash::getPrimitivesInGrid(const Vector3int32& grid, G3D::Array<Primitive*>& found)
{
	const Bucket& bucket = buckets[getHash(grid)];

	for (size_t i = bucket.size(); i-- > 0;) {
		if (bucket[i].gridId == grid) {
			found.append(bucket[i].primitive);
		}
	}
}

void SpatialHash::getPrimitivesTouchingExtents(
	const Extents& extents, const Primitive* ignore, G3D::Array<Primitive*>& answer
)
{
	Vector3int32 min;
	Vector3int32 max;

	computeMinMax(extents, min, max);

	G3D::Array<Primitive*> foundThisGrid;

	for (int i = min.x; i <= max.x; i++) {
		for (int j = min.y; j <= max.y; j++) {
			for (int k = min.z; k <= max.z; k++) {
				foundThisGrid.resize(0, false);

				getPrimitivesInGrid(Vector3int32(i, j, k), foundThisGrid);

				for (int index = 0; index < foundThisGrid.size(); index++) {
					Primitive* p = foundThisGrid[index];

					if (p != ignore && !answer.contains(p) && extents.overlapsOrTouches(p->getFastFuzzyExtents())) {
						answer.append(p);
					}
				}
			}
		}
	}
}

SpatialHash::~SpatialHash()
{
	for (const Bucket& bucket : buckets) {
		for (const BucketEntry& entry : bucket) {
			delete entry.node;

			nodesOut--;
		}
	}

	while (extraNodes != nullptr) {
		SpatialNode* temp = extraNodes;

		extraNodes = temp->nextHashLink;

		delete temp;
	}
}

SpatialHash::SpatialHash(World* world, ContactManager* contactManager)
	: world(world), contactManager(contactManager), buckets(numBuckets()), extraNodes(nullptr), nodesOut(0),
	  maxBucket(0)
{
}

unsigned int SpatialHash::countGrids(const Bucket& bucket)
{
	std::set<Vector3int32> grids;

	for (const BucketEntry& entry : bucket) {
		grids.insert(entry.gridId);
	}

	return grids.size();
}

void SpatialHash::doStats() const
{
	std::set<int> set1;
	std::set<int> set2;
	std::set<int> set3;
	std::set<int> set4;
	std::vector<unsigned int> bucketCounts(numBuckets());
	std::vector<unsigned int> gridCounts(numBuckets());

	for (unsigned int i = 0; i < numBuckets(); i++) {
		bucketCounts[i] = numNodes(i);
		gridCounts[i] = countGrids(buckets[i]);
	}

	std::sort(bucketCounts.begin(), bucketCounts.end());
	std::sort(gridCounts.begin(), gridCounts.end());

	StandardOut::singleton()->print(MESSAGE_INFO, "CURRENT HASH DISTRIBUTION");

	for (unsigned int i = 0; i < 100; i++) {
		unsigned int index = (i + 1) * numBuckets() / 100 - 1;
		StandardOut::singleton()->print(MESSAGE_INFO, "Slot: %d      Count: %d", i, bucketCounts[index]);
	}

	StandardOut::singleton()->print(MESSAGE_INFO, "TOP HASH DISTRIBUTION");

	for (unsigned int i = 0; i < 100; i++) {
		unsigned int index = numBuckets() - 1 - i;
		StandardOut::singleton()->print(MESSAGE_INFO, "Slot: %d      Count: %d", i, bucketCounts[index]);
	}

	StandardOut::singleton()->print(MESSAGE_INFO, "TOP GRID COLLISIONS DISTRIBUTION");

	for (unsigned int i = 0; i < 100; i++) {
		unsigned int index = numBuckets() - 1 - i;
		StandardOut::singleton()->print(MESSAGE_INFO, "Slot: %d      Count: %d", i, gridCounts[index]);
	}
}

} // namespace RBX
