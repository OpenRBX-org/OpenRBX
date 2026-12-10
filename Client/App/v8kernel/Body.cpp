#include "v8kernel/Body.h"

#include "util/Math.h"
#include "v8kernel/Link.h"
#include "v8kernel/SimBody.h"

#include <atomic>
#include <cstddef>

namespace RBX {

void Body::updatePV() const
{
	if (parent != nullptr && stateIndex != root->getStateIndex()) {
		const PV& parentPv = parent->getPV();

		pv = parentPv.pvAtLocalCoord(link != nullptr ? link->getChildInParent() : meInParent);

		stateIndex = root->getStateIndex();
	}
}

void Body::updateBranchPV() const
{
	updatePV();

	for (int i = 0; i < numChildren(); ++i) {
		getChild(i)->updateBranchPV();
	}
}

int Body::getNextStateIndex()
{
	static const int blockSize = 0x1000;
	static std::atomic<int> nextBlock(2);

	thread_local int current = 0;
	thread_local int last = 0;

	if (current == last) {
		int block = nextBlock.load(std::memory_order_relaxed);
		int start;

		do {
			start = block > 0x7fffffff - blockSize ? 1 : block;
		} while (!nextBlock.compare_exchange_weak(block, start + blockSize, std::memory_order_relaxed));

		current = start - 1;
		last = current + blockSize;
	}

	return ++current;
}

void Body::advanceStateIndex()
{
	stateIndex = getNextStateIndex();
}

void Body::makeCofmDirty()
{
	if (cofm == nullptr || !cofm->getIsDirty()) {

		if (parent != nullptr) {

			parent->makeCofmDirty();
		}
		else {

			if (simBody != nullptr) {
				simBody->makeDirty();
			}
		}

		if (cofm != nullptr) {
			cofm->makeDirty();
		}
	}
}

void Body::step(float dt, bool throttling)
{
	if (throttling && canThrottle) {
		simBody->resetAccumulators();
		return;
	}

	simBody->step(dt);

	pv = cofm == nullptr ? simBody->getPV() : simBody->getOwnerPV();

	stateIndex = getNextStateIndex();
}

void Body::setPv(const PV& _pv)
{
	if (parent == nullptr) {

		pv = _pv;

		if (simBody != nullptr) {
			simBody->makeDirty();
		}

		advanceStateIndex();
	}
}

void Body::setVelocity(const Velocity& worldVelocity)
{
	if (parent == nullptr) {
		pv.velocity = worldVelocity;
		advanceStateIndex();

		if (simBody != nullptr) {
			simBody->makeDirty();
		}
	}
}

void Body::setMass(float _mass)
{
	if (mass != _mass) {
		makeCofmDirty();

		mass = _mass;
	}
}

void Body::setMoment(const Matrix3& _momentInBody)
{
	if (moment != _momentInBody) {
		makeCofmDirty();

		moment = _momentInBody;
	}
}

void Body::setMeInParent(const CoordinateFrame& _meInParent)
{
	if (link != nullptr) {

		link->setBody(nullptr);
		link = nullptr;
	}

	if (parent != nullptr) {
		meInParent = _meInParent;
		makeCofmDirty();
		root->advanceStateIndex();
	}
}

void Body::setMeInParent(Link* _link)
{
	if (link != nullptr && link != _link) {
		link->setBody(nullptr);
	}

	if (parent != nullptr) {
		link = _link;
		_link->setBody(this);
		makeCofmDirty();
		root->advanceStateIndex();
	}
}

void Body::setCoordinateFrame(const CoordinateFrame& worldCoord)
{
	setPv(PV(worldCoord, getPV().velocity));
}

Vector3 Body::getBranchCofmPos() const
{
	return cofm != nullptr ? getPV().position.pointToWorldSpace(cofm->getCofmInBody()) : getPV().position.translation;
}

CoordinateFrame Body::getBranchCofmCoordinateFrame() const
{
	return CoordinateFrame(getCoordinateFrame().rotation, getBranchCofmPos());
}

void Body::resetRoot(Body* newRoot)
{
	root = newRoot;

	for (int i = 0; i < numChildren(); ++i) {
		getChild(i)->resetRoot(newRoot);
	}
}

Matrix3 Body::getIWorldAtPoint(const Vector3& point) const
{
	return Math::getIWorldAtPoint(getPV().position.translation, point, getIWorld(), getMass());
}

Matrix3 Body::getBranchIWorldAtPoint(const Vector3& point) const
{
	return Math::getIWorldAtPoint(getBranchCofmPos(), point, getBranchIWorld(), getBranchMass());
}

float Body::kineticEnergy() const
{
	return ((getIWorld() * pv.velocity.rotational).dot(pv.velocity.rotational) +
			pv.velocity.linear.dot(pv.velocity.linear) * mass) *
		   0.5f;
}

void Body::onChildRemoved(Body* child)
{
	children.fastRemove(child);

	if (numChildren() == 0) {
		delete cofm;
		cofm = nullptr;
	}

	makeCofmDirty();
}

void Body::onChildAdded(Body* child)
{
	makeCofmDirty();

	children.fastAppend(child);

	if (cofm == nullptr) {
		cofm = new Cofm(this);
	}
}

void Body::setParent(Body* newParent)
{
	if (parent != newParent) {

		if (link != nullptr) {
			link->setBody(nullptr);
			link = nullptr;
		}

		if (parent != nullptr) {
			parent->onChildRemoved(this);
		}
		else {
			delete simBody;
			simBody = nullptr;
		}

		parent = newParent;

		if (newParent != nullptr) {
			newParent->onChildAdded(this);
		}
		else {
			simBody = new SimBody(this);
		}

		Body* newRoot = calcRoot();

		newRoot->advanceStateIndex();

		resetRoot(newRoot);
	}
}

Body::Body()
	: root(nullptr), parent(nullptr), index(-1), cofm(nullptr), simBody(nullptr), canThrottle(true), link(nullptr),
	  moment(Matrix3::identity()), mass(0.0f), stateIndex(getNextStateIndex())
{
	root = this;
	simBody = new SimBody(this);
}

Body::~Body()
{
	if (parent != nullptr) {
		setParent(nullptr);
	}

	delete simBody;
	simBody = nullptr;
}

Body* Body::getWorldBody()
{
	static Body b;

	return &b;
}

} // namespace RBX
