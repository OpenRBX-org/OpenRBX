#ifndef V8WORLD_ASSEMBLY2_H
#define V8WORLD_ASSEMBLY2_H

#include "util/ComputeProp.h"
#include "util/IndexArray.h"
#include "util/RunningAverage.h"
#include "v8world/IPipelined.h"
#include "v8world/Primitive.h"

#include <G3D/Vector3.h>
#include <atomic>
#include <vector>

namespace RBX {

using G3D::Vector3;

class Body;
class EdgeIterator;
class PrimIterator;
class Edge;
class Joint;
class Mechanism;
class MotorJoint;
class RigidJoint;
class Primitive;

namespace Sim {

enum AssemblyState
{
	ANCHORED = 0,
	RECURSIVE_WAKE_PENDING = 1,
	WAKE_PENDING = 2,
	AWAKE = 3,
	SLEEPING_CHECKING = 4,
	SLEEPING_DEEPLY = 5,
};

} // namespace Sim

class SleepInfo
{
public:
	SleepInfo();
	~SleepInfo();

private:
	friend class Assembly;
	friend class SleepStage;

	static float sleepTolerance() { return 0.02f; }

	Sim::AssemblyState state;
	int sleepCount;
	RunningAverageState runningAverageState;
	int stepIndex;
};

class Assembly : public IPipelined
{
	using PrimIterator = RBX::PrimIterator;
	using EdgeIterator = RBX::EdgeIterator;

private:
	SleepInfo* sleepInfo;
	Primitive* rootPrimitive;
	Assembly* parent;
	std::vector<Assembly*> children;
	IndexArray<Primitive, &Primitive::clumpIndexFunc> primitives;
	std::vector<Primitive*> assemblyPrimitives;
	unsigned long long assemblyPrimitivesVersion;
	Mechanism* mechanism;

	static std::atomic<unsigned long long> treeVersion;

	void removeChild(Assembly*);
	void addChild(Assembly* child);

	ComputeProp<float, Assembly> maxRadius;
	ComputeProp<bool, Assembly> canSleep;

	float computeMaxRadius() const;
	bool computeCanSleep() const;
	void onPrimitivesChanged();
	void onPrimitiveRemoved(Primitive*);
	void onPrimitiveAdded(Primitive*);
	Body* getRootBody();
	const Body* getRootBody() const;
	const MotorJoint* getMotorImp(unsigned int& index) const;
	static Joint* getJointToParent(Primitive* primitive);

public:
	Assembly(const Assembly&) = delete;
	Assembly& operator=(const Assembly&) = delete;

	Assembly(Primitive* root);
	~Assembly() override;

	void setParent(Assembly* value);

	void insertPrimitive(Primitive* primitive) { primitives.fastAppend(primitive); }
	void removePrimitive(Primitive* primitive) { primitives.fastRemove(primitive); }

	static void onTreeChanged() { treeVersion.fetch_add(1, std::memory_order_relaxed); }

	const std::vector<Primitive*>& getAssemblyPrimitives();

	static void addRigidChild(Primitive* parent, RigidJoint* joint, Primitive* child);
	static void addMotorChild(Primitive* parent, MotorJoint* joint, Primitive* child);
	static void addGroundChild(Primitive* child);

	Assembly* getParent();

	Primitive* getClumpPrimitive() { return rootPrimitive; }
	const Primitive* getClumpPrimitive() const { return rootPrimitive; }
	Primitive* getAssemblyPrimitive();
	const Primitive* getAssemblyPrimitiveConst() const;
	Assembly* getRootAssembly();
	const Assembly* getRootAssemblyConst() const;
	Assembly* getRootClump();

	bool getAnchored() const;

	void notifyMoved();

	int getDof() const;

	void putInKernel(Kernel* kernel) override;
	void removeFromKernel() override;

	void setMechanism(Mechanism* value) { mechanism = value; }
	Mechanism* getMechanism();

	void stepUi(int frameCount);

	void setSleepInfo(SleepInfo* value) { sleepInfo = value; }
	SleepInfo* getSleepInfo() { return sleepInfo; }
	Sim::AssemblyState getSleepStatus() const;
	bool moving() const;
	bool getCanSleep() { return canSleep; }
	float getMaxRadius() { return maxRadius; }

	void onPrimitiveCanSleepChanged(Primitive* primitive);

	PrimIterator assemblyPrimBegin() const;
	PrimIterator assemblyPrimEnd() const;

	EdgeIterator externalEdgeBegin() const;
	EdgeIterator externalEdgeEnd() const;

	Assembly* otherAssembly(Edge* edge) const;

	unsigned int numMotors() const;
	MotorJoint* getMotor(unsigned int index);
	const MotorJoint* getMotorConst(unsigned int index) const;
};

class Clump : public Assembly
{
public:
	Clump(Primitive* root) : Assembly(root) {}
};

bool lessAssembly(const Assembly* a, const Assembly* b);

} // namespace RBX

#endif // V8WORLD_ASSEMBLY2_H
