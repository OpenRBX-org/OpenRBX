#ifndef V8WORLD_CONTACT_H
#define V8WORLD_CONTACT_H

#include "v8kernel/Connector.h"
#include "v8world/Ball.h"
#include "v8world/Block.h"
#include "v8world/Primitive.h"

#include <G3D/Vector3int16.h>
#include <vector>

namespace RBX {

using G3D::Vector3int16;

class Kernel;

class Contact : public Edge
{
public:
	struct GeoPairRequest
	{
		unsigned char type;
		unsigned char body0;
		unsigned char body1;
		unsigned char id0;
		unsigned char id1;
		unsigned char id2;
	};

	struct GeoPairRequests
	{
		static const int capacity = 24;

		int count;
		GeoPairRequest requests[capacity];
	};

	Contact(Primitive* p0, Primitive* p1);
	~Contact() override = default;

	int& steppingIndexFunc() { return steppingIndex; }

	bool step(int uiStepId);

	bool stepConcurrent(int uiStepId, GeoPairRequests& requests, int& matches);
	void stepDeferred(const GeoPairRequests& requests);

	bool getComputedTouching() const { return computedTouching; }

	virtual bool isQuiet() const { return false; }

	static void addContactPairMatches(int value) { contactPairMatches += value; }

	bool computeIsAdjacent(float spaceAllowed);
	static bool isContact(Edge*);

	void onPrimitiveContactParametersChanged();

private:
	void putInKernel(Kernel* _kernel) override;
	void removeFromKernel() override;
	EdgeType getEdgeType() const override;

protected:
	Body* getBody(int index) const { return getPrimitive(index)->getBody(); }

	ContactConnector* createConnector();
	void deleteConnector(ContactConnector*& c);

	virtual void deleteAllConnectors() = 0;
	virtual bool computeContact(GeoPairRequests& requests) = 0;
	virtual void applyContact(bool touching, const GeoPairRequests& requests) = 0;
	virtual bool tryApplyContact(bool touching, const GeoPairRequests& requests, int& matches) = 0;

public:
	virtual bool computeIsColliding(float overlapIgnored) = 0;

private:
	friend class BlockBlockContact;

	static bool ignoreBool;

protected:
	static int contactPairMatches;
	static int contactPairMisses;

private:
	int lastContactStep;
	int steppingIndex;
	float jointK;
	float elasticJointK;
	float kFriction;
	bool computedTouching;
	bool applyDeferred;
	bool newTouch;
};

class BallBallContact : public Contact
{
public:
	BallBallContact(Primitive* p0, Primitive* p1);

	~BallBallContact() override = default;

private:
	Ball* ball(int index) { return static_cast<Ball*>(getPrimitive(index)->getGeometry()); }

	void deleteAllConnectors() override;
	bool computeContact(GeoPairRequests& requests) override;
	void applyContact(bool touching, const GeoPairRequests& requests) override;
	bool tryApplyContact(bool touching, const GeoPairRequests& requests, int& matches) override;
	bool computeIsColliding(float overlapIgnored) override;

	ContactConnector* ballBallConnector;
};

class BallBlockContact : public Contact
{
public:
	BallBlockContact(Primitive* p0, Primitive* p1);

	~BallBlockContact() override = default;

private:
	Primitive* ballPrim() { return getPrimitive(0); }
	Primitive* blockPrim() { return getPrimitive(1); }

	Ball* ball() { return static_cast<Ball*>(ballPrim()->getGeometry()); }
	Block* block() { return static_cast<Block*>(blockPrim()->getGeometry()); }

	void deleteAllConnectors() override;
	bool computeContact(GeoPairRequests& requests) override;
	void applyContact(bool touching, const GeoPairRequests& requests) override;
	bool tryApplyContact(bool touching, const GeoPairRequests& requests, int& matches) override;
	bool computeIsColliding(float overlapIgnored) override;

	bool computeIsColliding(int& onBorder, Vector3int16& clip, Vector3& projectionInBlock, float overlapIgnored);

	ContactConnector* ballBlockConnector;
	GeoPairType pairType;
	const Vector3* offset;
	NormalId normalID;
};

class BlockBlockContact : public Contact
{
public:
	BlockBlockContact(Primitive* p0, Primitive* p1);

	static void* operator new(size_t size);
	static void operator delete(void* block);

	static float contactPairHitRatio();
	static int getFeatureQueries() { return featureQueries; }

	bool isQuiet() const override;

private:
	Block* block(int index) { return static_cast<Block*>(getPrimitive(index)->getGeometry()); }

	enum GeoPairRequestType
	{
		REQUEST_EDGE_EDGE,
		REQUEST_POINT_PLANE,
		REQUEST_EDGE_EDGE_PLANE,
	};

	void deleteAllConnectors() override;
	bool computeContact(GeoPairRequests& requests) override;
	void applyContact(bool touching, const GeoPairRequests& requests) override;
	bool tryApplyContact(bool touching, const GeoPairRequests& requests, int& matches) override;
	bool computeIsColliding(float overlapIgnored) override;

	bool getBestPlaneEdge(bool& temp, float overlapIgnored);

	void addRequest(
		GeoPairRequests& requests, GeoPairRequestType type, int body0, int body1, int id0, int id1, int id2
	);
	void getRequestMatch(
		const GeoPairRequest& request, Body*& b0, Body*& b1, GeoPairType& pairType, int& param0, int& param1
	);
	void loadGeoPair(const GeoPairRequest& request, ContactConnector* c);

	ContactConnector* matchContactConnector(Body* b0, Body* b1, GeoPairType _pairType, int param0, int param1);
	void deleteUnmatchedConnectors();

	int computePlaneContact(GeoPairRequests& requests);
	int intersectRectQuad(GeoPairRequests& requests, Vector2& planeRect, Vector2 (&otherQuad)[4]);

	std::vector<ContactConnector*> connectors;
	std::vector<bool> matched;

	int separatingAxisId;
	int separatingBodyId;

	int feature[2];

	int bPlane;
	int bOther;

	NormalId planeID;
	NormalId otherPlaneID;

	static int featureQueries;
};

inline float BlockBlockContact::contactPairHitRatio()
{
	int denom = contactPairMatches + contactPairMisses;

	return denom == 0 ? -1.0f : (float) contactPairMatches / denom;
}

inline BallBallContact::BallBallContact(Primitive* p0, Primitive* p1) : Contact(p0, p1), ballBallConnector(nullptr)
{
}

inline void Contact::putInKernel(Kernel* _kernel)
{
	IPipelined::putInKernel(_kernel);

	onPrimitiveContactParametersChanged();
}

inline void Contact::removeFromKernel()
{
	deleteAllConnectors();

	IPipelined::removeFromKernel();
}

inline Edge::EdgeType Contact::getEdgeType() const
{
	return CONTACT;
}

inline void BallBallContact::deleteAllConnectors()
{
	deleteConnector(ballBallConnector);
}

inline void BallBlockContact::deleteAllConnectors()
{
	deleteConnector(ballBlockConnector);
}

inline BallBlockContact::BallBlockContact(Primitive* p0, Primitive* p1) : Contact(p0, p1), ballBlockConnector(nullptr)
{
}

inline BlockBlockContact::BlockBlockContact(Primitive* p0, Primitive* p1)
	: Contact(p0, p1), separatingAxisId(0), separatingBodyId(0)
{
	feature[0] = -1;
	feature[1] = -1;
}

} // namespace RBX

#endif // V8WORLD_CONTACT_H
