#ifndef V8KERNEL_CONNECTOR_H
#define V8KERNEL_CONNECTOR_H

#include "util/IndexArray.h"
#include "util/NormalId.h"
#include "v8kernel/KernelIndex.h"
#include "v8kernel/KernelInput.h"
#include "v8kernel/Pair.h"
#include "v8kernel/Point.h"

#include <G3D/Vector3.h>

namespace RBX {

class Kernel;
class KernelData;

using G3D::Vector3;

class Connector : public KernelIndex
{
public:
	enum KernelType
	{
		OTHER_CONNECTOR,
		CONTACT_CONNECTOR,
		ROTATE_CONNECTOR,
		POINT_TO_POINT_CONNECTOR,
		NORMAL_BREAK_CONNECTOR,
	};

	Connector(KernelType kernelType = OTHER_CONNECTOR) : kernelType(kernelType) {}

	virtual ~Connector() = default;

	virtual void computeForce(float dt, bool throttling) = 0;
	virtual bool canThrottle() const;
	virtual bool getBroken();
	virtual float potentialEnergy();

	KernelType getKernelType() const { return kernelType; }

private:
	friend class Kernel;
	friend class KernelData;

	int& getKernelIndex() { return kernelIndex; }

	KernelType kernelType;
};

class RotateConnector : public Connector
{
public:
	RotateConnector(Point* base0, Point* ray0, Point* ref0, Point* ref1, float kValue, float armLength);

	KernelInput& getKernelInput() { return kernelInput; }

	void computeForce(float dt, bool throttling) override;

	void computeAppliedTorque();
	void torqueToRoot(Body* root);

	Body* getBody(int index) { return (index == 0 ? ref0 : ref1)->getBody(); }

private:
	void computeParams(Vector3& normal, float& rotation, float& rotVel);

	float k;
	Point* base0;
	Point* ray0;
	Point* ref0;
	Point* ref1;
	float lastRotation;
	int windings;
	KernelInput kernelInput;
	Vector3 appliedTorque;
};

class PointToPointBreakConnector : public Connector
{
public:
	PointToPointBreakConnector(
		Point* point0, Point* point1, float k, float breakForce, KernelType kernelType = POINT_TO_POINT_CONNECTOR
	)
		: Connector(kernelType), point0(point0), point1(point1), k(k), breakForce(breakForce), broken(false),
		  applied(false)
	{
	}

	void computeForce(float dt, bool throttling) override;

	bool computeAppliedForce();
	void forceToPoint(Point* point);

	Point* getPoint(int index) { return index == 0 ? point0 : point1; }

	bool getBroken() override;
	float potentialEnergy() override;

	void setBroken();

protected:
	void forceToPoints(const Vector3& force)
	{
		point0->accumulateForce(-force);
		point1->accumulateForce(force);
	}

	Point* point0;
	Point* point1;
	float k;
	float breakForce;
	bool broken;
	bool applied;
	Vector3 appliedForce;
};

class NormalBreakConnector : public PointToPointBreakConnector
{
public:
	NormalBreakConnector(Point* point0, Point* point1, float k, float breakForce, NormalId normalIdBody0)
		: PointToPointBreakConnector(point0, point1, k, breakForce, NORMAL_BREAK_CONNECTOR),
		  normalIdBody0(normalIdBody0)
	{
	}

	void computeForce(float dt, bool throttling) override;

	bool computeAppliedForce();

private:
	NormalId normalIdBody0;
};

class ContactConnector : public Connector
{
public:
	ContactConnector(float _k, float _kNeg, float _kFriction) : Connector(CONTACT_CONNECTOR), applied(false)
	{
		k = _k;
		kNeg = _kNeg;
		kFriction = _kFriction;

		reset();
	}

	void reset()
	{
		frictionOffset = Vector3::zero();

		firstApproach = 0;
		threshold = 0;
		forceMagLast = 0;
	}

	void setBallBall(Body* body0, Body* body1, float radius0, float radiusSum)
	{
		geoPair.setBallBall(body0, body1, radius0, radiusSum);
	}

	void setBallBlock(
		Body* body0, Body* body1, float radius0, const Vector3* offset1, NormalId normalID1, GeoPairType geoPairType
	)
	{
		geoPair.setBallBlock(body0, body1, radius0, offset1, normalID1, geoPairType);
	}

	void setPointPlane(
		Body* body0, Body* body1, const Vector3* offset0, const Vector3* offset1, int point0ID, NormalId planeID
	)
	{
		geoPair.setPointPlane(body0, body1, offset0, offset1, point0ID, planeID);
	}

	void setEdgeEdgePlane(
		Body* body0,
		Body* body1,
		const Vector3* offset0,
		const Vector3* offset1,
		NormalId normalID0,
		NormalId normalID1,
		NormalId planeID,
		float edgeLength0
	)
	{
		geoPair.setEdgeEdgePlane(body0, body1, offset0, offset1, normalID0, normalID1, planeID, edgeLength0);
	}

	void setEdgeEdge(
		Body* body0, Body* body1, const Vector3* offset0, const Vector3* offset1, NormalId normalID0, NormalId normalID1
	)
	{
		geoPair.setEdgeEdge(body0, body1, offset0, offset1, normalID0, normalID1);
	}

	bool match(Body* body0, Body* body1, GeoPairType geoPairType, int point0ID, int point1ID)
	{
		return geoPair.match(body0, body1, geoPairType, point0ID, point1ID);
	}

	void computeForce(float dt, bool throttling) override;
	bool canThrottle() const override;

	bool computeAppliedForce(float dt);
	void forceToRoot(Body* root);

	Body* getBody(int index) { return geoPair.getBody(index); }

protected:
	GeoPair geoPair;
	float k;
	float kFriction;
	float kNeg;
	float firstApproach;
	float threshold;
	float forceMagLast;
	Vector3 frictionOffset;
	bool applied;
	Vector3 appliedForce;
	Vector3 appliedPosition;
};

} // namespace RBX

#endif // V8KERNEL_CONNECTOR_H
