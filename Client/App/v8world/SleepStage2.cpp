#include "v8world/SleepStage2.h"

#include "util/Velocity.h"
#include "util/WorkerPool.h"
#include "v8kernel/Body.h"
#include "v8world/Clump2.h"
#include "v8world/Joint.h"
#include "v8world/Primitive.h"
#include "v8world/SimJobStage.h"

#include <algorithm>
#include <atomic>
#include <cstddef>

namespace RBX {

inline static bool isSleeping(Sim::AssemblyState state)
{
	return state == Sim::SLEEPING_CHECKING || state == Sim::SLEEPING_DEEPLY;
}

Sim::AssemblyState SleepStage::getState(Assembly* assembly)
{
	return assembly->inPipeline() && assembly->inOrDownstreamOfStage(this) ? assembly->getSleepInfo()->state
																		   : Sim::ANCHORED;
}

SleepStage::AssemblySet* SleepStage::stateToSet(Sim::AssemblyState state)
{
	switch (state) {
	case Sim::RECURSIVE_WAKE_PENDING:
		return &recursiveWakePending;

	case Sim::WAKE_PENDING:
		return &wakePending;

	case Sim::SLEEPING_CHECKING:
		return &sleepingChecking;

	case Sim::SLEEPING_DEEPLY:
		return &sleepingDeeply;

	default:
		return &awake;
	}
}

int SleepStage::getSleepCount(Assembly* assembly)
{
	return assembly->getSleepInfo()->sleepCount;
}

void SleepStage::incrementSleepCount(Assembly* assembly)
{
	assembly->getSleepInfo()->sleepCount++;
}

void SleepStage::resetSleepCount(Assembly* assembly)
{
	assembly->getSleepInfo()->sleepCount = 0;
}

bool SleepStage::isMoving(Assembly* assembly)
{
	Sim::AssemblyState state = getState(assembly);

	return state == Sim::AWAKE || state == Sim::WAKE_PENDING || state == Sim::RECURSIVE_WAKE_PENDING;
}

bool SleepStage::atLeastOneAssemblyMoving(Assembly* a0, Assembly* a1)
{
	return isMoving(a0) || isMoving(a1);
}

bool SleepStage::canThrottle(Assembly* assembly)
{
	return assembly->getAssemblyPrimitiveConst()->getBody()->getCanThrottle();
}

Sim::EdgeState SleepStage::computeContactState(bool moving, bool touching, bool canCollide, bool wasTouching)
{
	if (moving) {
		return touching && canCollide ? Sim::TOUCHING : Sim::STEPPING;
	}

	if (wasTouching && touching && canCollide) {
		return Sim::TOUCHING_SLEEPING;
	}

	return Sim::SLEEPING;
}

bool SleepStage::isAffecting(Edge* edge)
{
	Sim::EdgeState state = edge->getEdgeState();

	return edge->getEdgeType() != Edge::CONTACT || state == Sim::TOUCHING || state == Sim::TOUCHING_SLEEPING;
}

void SleepStage::wakeAssemblyAndNeighbors(Assembly* assembly)
{
	wakeAssemblyAndNeighbors(assembly, 0);
}

bool SleepStage::edgeIsAwake(Edge* edge)
{
	return edge->inOrDownstreamOfStage(this);
}

void SleepStage::updateWakeable(Edge* edge)
{
	edge->setWakeable(edgeIsAwake(edge) && (edge->getEdgeState() == Sim::SLEEPING || isAffecting(edge)));
}

template <class Visitor>
bool SleepStage::visitAffectingEdges(Assembly* assembly, Visitor visit)
{
	PrimIterator pEnd = assembly->assemblyPrimEnd();

	for (PrimIterator pIt = assembly->assemblyPrimBegin(); pIt != pEnd; ++pIt) {
		Primitive* p = *pIt;

		const std::vector<Edge*>& wakeable = p->getWakeableEdges();

		if (wakeable.empty()) {
			continue;
		}

		Assembly* own = p->getAssembly();

		for (Edge* edge : wakeable) {
			if (isAffecting(edge) && own != edge->otherPrimitive(p)->getAssembly() && !visit(edge)) {
				return false;
			}
		}
	}

	return true;
}

bool SleepStage::computeCanSleep(Assembly* assembly)
{
	return !Primitive::disableSleep && assembly->getCanSleep();
}

bool SleepStage::forceNeighborAwake(Assembly* a)
{
	CoordinateFrame cofm = a->getAssemblyPrimitiveConst()->getBody()->getBranchCofmCoordinateFrame();
	float radius = a->getMaxRadius();
	bool withinTolerance =
		a->getSleepInfo()->runningAverageState.withinTolerance(cofm, radius, 2.0f * sleepTolerance());

	return !withinTolerance;
}

bool SleepStage::okNeighborSleep(Assembly* a)
{
	CoordinateFrame cofm = a->getAssemblyPrimitiveConst()->getBody()->getBranchCofmCoordinateFrame();
	float radius = a->getMaxRadius();

	return a->getSleepInfo()->runningAverageState.withinTolerance(cofm, radius, sleepTolerance());
}

bool SleepStage::computeShouldSleep(Assembly* a)
{
	CoordinateFrame cofm = a->getAssemblyPrimitiveConst()->getBody()->getBranchCofmCoordinateFrame();
	float maxRadius = a->getMaxRadius();
	RunningAverageState& runningAverageState = a->getSleepInfo()->runningAverageState;

	runningAverageState.update(cofm, maxRadius);

	return runningAverageState.withinTolerance(cofm, maxRadius, sleepTolerance());
}

bool SleepStage::preventNeighborSleep(Assembly* a)
{
	if (getState(a) == Sim::AWAKE) {
		if (!okNeighborSleep(a)) {
			return true;
		}
	}

	return false;
}

Sim::AssemblyState SleepStage::computeAssemblyState(Assembly* assembly)
{
	if (!computeCanSleep(assembly)) {
		return Sim::AWAKE;
	}

	bool allNeighborsSleeping = true;

	bool forcedAwake = !visitAffectingEdges(assembly, [this, assembly, &allNeighborsSleeping](Edge* edge) {
		Assembly* other = assembly->otherAssembly(edge);

		if (getState(other) == Sim::AWAKE) {
			allNeighborsSleeping = false;

			if (forceNeighborAwake(other)) {
				return false;
			}
		}

		return true;
	});

	if (forcedAwake) {
		return Sim::AWAKE;
	}

	return allNeighborsSleeping ? Sim::SLEEPING_DEEPLY : Sim::SLEEPING_CHECKING;
}

int SleepStage::getMetric(MetricType metricType)
{
	switch (metricType) {
	case NUM_CONTACTSTAGE_CONTACTS:
		return numContactsInStage;

	case NUM_STEPPING_CONTACTS:
		return steppingContacts.size();

	case NUM_TOUCHING_CONTACTS:
		return numContactsInKernel;

	default:
		return IWorldStage::getMetric(metricType);
	}
}

bool SleepStage::shouldSleep(Assembly* assembly)
{
	if (!computeCanSleep(assembly)) {
		return false;
	}

	if (!computeShouldSleep(assembly)) {
		return false;
	}

	return visitAffectingEdges(assembly, [this, assembly](Edge* edge) {
		return !preventNeighborSleep(assembly->otherAssembly(edge));
	});
}

void SleepStage::onAssemblyAdded(Assembly* assembly)
{
	assembly->putInPipeline(this);
	assembly->setSleepInfo(new SleepInfo());
	assembly->getAssemblyPrimitive()->getBody()->resetAccumulators();

	wakePending.insert(assembly);
}

SleepStage::~SleepStage() = default;

void SleepStage::changeJointState(Joint* j, Sim::EdgeState newState)
{
	bool wasStepping = j->getEdgeState() == Sim::STEPPING, isStepping = newState == Sim::STEPPING;

	if (wasStepping != isStepping) {
		if (wasStepping) {
			steppingJoints.erase(j);

			getDownstreamWS()->onEdgeRemoving(j);
		}
		else {
			steppingJoints.insert(j);

			getDownstreamWS()->onEdgeAdded(j);
		}
	}

	j->setEdgeState(newState);

	updateWakeable(j);
}

void SleepStage::changeAssemblyState(Assembly* a, Sim::AssemblyState newState)
{
	Sim::AssemblyState oldState = getState(a);

	AssemblySet* oldSet = stateToSet(oldState);
	AssemblySet* newSet = stateToSet(newState);

	oldSet->erase(a);

	newSet->insert(a);

	if ((oldState == Sim::SLEEPING_CHECKING || oldState == Sim::SLEEPING_DEEPLY) &&
		newState != Sim::SLEEPING_CHECKING && newState != Sim::SLEEPING_DEEPLY) {
		a->getAssemblyPrimitive()->getBody()->resetAccumulators();
	}

	if (newState == Sim::AWAKE) {
		if (!a->downstreamOfStage(this)) {
			static_cast<SimJobStage*>(getDownstream())->onAssemblyAdded(a);

			if (!externalBodyForceAdded) {
				const Primitive* primitive = a->getAssemblyPrimitiveConst();
			}
		}
	}
	else if (isSleeping(newState)) {
		a->getAssemblyPrimitive()->getBody()->setVelocity(Velocity::zero());

		if (a->downstreamOfStage(this)) {
			static_cast<SimJobStage*>(getDownstream())->onAssemblyRemoving(a);
		}
	}

	resetSleepCount(a);
	a->getSleepInfo()->state = newState;
}

void SleepStage::onAssemblyRemoving(Assembly* assembly)
{
	if (getState(assembly) != Sim::SLEEPING_DEEPLY) {
		changeAssemblyState(assembly, Sim::SLEEPING_DEEPLY);
	}

	sleepingDeeply.erase(assembly);

	delete assembly->getSleepInfo();

	assembly->setSleepInfo(nullptr);
	assembly->removeFromStage(this);
}

void SleepStage::onEdgeAdded(Edge* e)
{
	Assembly* a0 = e->getPrimitive(0)->getAssembly();
	Assembly* a1 = e->getPrimitive(1)->getAssembly();

	e->putInPipeline(this);

	if (e->getEdgeType() == Edge::CONTACT) {
		steppingContacts.fastAppend(static_cast<Contact*>(e));
		e->setEdgeState(Sim::STEPPING);
		numContactsInStage++;
	}
	else {
		e->setEdgeState(Sim::SLEEPING);
		changeJointState(static_cast<Joint*>(e), Sim::STEPPING);
	}
}

SleepStage::SleepStage(IStage* upstream, World* world)
	: IWorldStage(upstream, new SimJobStage(this, world), world), externalBodyForceAdded(false), numContactsInStage(0),
	  numContactsInKernel(0), throttling(false), uiStepId(-1), featureQueries(0),
	  profilingCollision(new Profiling::CodeProfiler("Collision")), profilingWake(new Profiling::CodeProfiler("Wake")),
	  profilingSleep(new Profiling::CodeProfiler("Sleep"))
{
}

void SleepStage::wakeEvent(Assembly* a)
{
	Sim::AssemblyState state = getState(a);

	if (state != Sim::ANCHORED && state != Sim::WAKE_PENDING && state != Sim::RECURSIVE_WAKE_PENDING) {
		changeAssemblyState(a, Sim::WAKE_PENDING);
	}
}

void SleepStage::recursiveWakeEvent(Assembly* a)
{
	Sim::AssemblyState state = getState(a);

	if (state != Sim::ANCHORED && state != Sim::RECURSIVE_WAKE_PENDING) {
		changeAssemblyState(a, Sim::RECURSIVE_WAKE_PENDING);
	}
}

void SleepStage::touchEvent(Contact* c)
{
	for (int i = 0; i < 2; i++) {
		Assembly* assembly = c->getPrimitive(0)->getAssembly();
		recursiveWakeEvent(assembly);
	}
}

void SleepStage::changeJointState(const std::vector<Joint*>& joints, Sim::EdgeState newState)
{
	for (unsigned int i = 0; i < joints.size(); i++) {
		changeJointState(joints[i], newState);
	}
}

void SleepStage::changeAssemblyState(const std::vector<Assembly*>& assemblies, Sim::AssemblyState newState)
{
	for (unsigned int i = 0; i < assemblies.size(); i++) {
		changeAssemblyState(assemblies[i], newState);
	}
}

void SleepStage::onWakeUpRequest(Assembly* assembly, bool recursive)
{
	if (assembly->inPipeline() && assembly->inOrDownstreamOfStage(this)) {
		if (recursive) {
			recursiveWakeEvent(assembly);
		}
		else {
			wakeEvent(assembly);
		}
	}
}

void SleepStage::stepJoints()
{
	static std::vector<Joint*> toSleeping;

	toSleeping.resize(0);

	JointSet::iterator it;

	for (it = steppingJoints.begin(); it != steppingJoints.end(); ++it) {
		Joint* j = *it;

		Primitive* prim0 = j->getPrimitive(0);
		Primitive* prim1 = j->getPrimitive(1);

		if (!throttling || !prim0->getBody()->getCanThrottle() || !prim1->getBody()->getCanThrottle()) {
			if (!atLeastOneAssemblyMoving(prim0->getAssembly(), prim1->getAssembly())) {
				toSleeping.push_back(j);
			}
		}
	}

	changeJointState(toSleeping, Sim::SLEEPING);
}

void SleepStage::stepAssembliesAwake()
{
	static std::vector<Assembly*> toSleepingChecking;

	toSleepingChecking.resize(0);

	WorkerPool& pool = WorkerPool::singleton();

	int numAwake = (int) awake.size();

	if (pool.getNumThreads() > 1 && numAwake >= 64) {
		static std::vector<Assembly*> awakeOrder;
		static std::vector<char> awakeStepped;
		static std::vector<char> awakeCanSleep;
		static std::vector<char> awakeShouldSleep;
		static std::vector<CoordinateFrame> awakeCofm;
		static std::vector<float> awakeRadius;
		static std::vector<RunningAverageState> awakeAverage;

		awakeOrder.resize(numAwake);
		awakeStepped.resize(numAwake);
		awakeCanSleep.resize(numAwake);
		awakeShouldSleep.resize(numAwake);
		awakeCofm.resize(numAwake);
		awakeRadius.resize(numAwake);
		awakeAverage.resize(numAwake);

		int index = 0;

		for (AssemblySetIt it = awake.begin(); it != awake.end(); ++it, ++index) {
			Assembly* assembly = *it;

			awakeOrder[index] = assembly;
			assembly->getSleepInfo()->stepIndex = index;

			awakeStepped[index] = !throttling || !canThrottle(assembly);
			awakeCanSleep[index] = computeCanSleep(assembly);
			awakeRadius[index] = assembly->getMaxRadius();
			awakeCofm[index] = assembly->getAssemblyPrimitiveConst()->getBody()->getBranchCofmCoordinateFrame();
		}

		auto updateAverages = [](int begin, int end) {
			for (int i = begin; i < end; ++i) {
				if (awakeStepped[i] && awakeCanSleep[i]) {
					awakeAverage[i] = awakeOrder[i]->getSleepInfo()->runningAverageState;
					awakeAverage[i].update(awakeCofm[i], awakeRadius[i]);
				}
			}
		};

		auto checkSleep = [this](int begin, int end) {
			for (int i = begin; i < end; ++i) {
				if (!awakeStepped[i]) {
					continue;
				}

				bool result =
					awakeCanSleep[i] && awakeAverage[i].withinTolerance(awakeCofm[i], awakeRadius[i], sleepTolerance());

				if (result) {
					Assembly* assembly = awakeOrder[i];

					result = visitAffectingEdges(assembly, [this, assembly, i](Edge* edge) {
						Assembly* other = assembly->otherAssembly(edge);

						if (getState(other) == Sim::AWAKE) {
							int j = other->getSleepInfo()->stepIndex;

							RunningAverageState& average = j < i && awakeStepped[j] && awakeCanSleep[j]
															   ? awakeAverage[j]
															   : other->getSleepInfo()->runningAverageState;

							return average.withinTolerance(awakeCofm[j], awakeRadius[j], sleepTolerance());
						}

						return true;
					});
				}

				awakeShouldSleep[i] = result;
			}
		};

		int blockSize = std::max(8, numAwake / (pool.getNumThreads() * 8));

		pool.parallelFor(numAwake, blockSize, updateAverages);
		pool.parallelFor(numAwake, blockSize, checkSleep);

		for (int i = 0; i < numAwake; ++i) {
			if (awakeStepped[i]) {
				Assembly* assembly = awakeOrder[i];

				if (awakeCanSleep[i]) {
					assembly->getSleepInfo()->runningAverageState = awakeAverage[i];
				}

				if (awakeShouldSleep[i]) {
					incrementSleepCount(assembly);

					if (getSleepCount(assembly) > 20) {
						toSleepingChecking.push_back(assembly);
					}
				}
				else {
					resetSleepCount(assembly);
				}
			}
		}

		changeAssemblyState(toSleepingChecking, Sim::SLEEPING_CHECKING);

		return;
	}

	for (AssemblySetIt it = awake.begin(); it != awake.end(); ++it) {
		Assembly* assembly = *it;

		if (!throttling || !canThrottle(assembly)) {
			if (shouldSleep(assembly)) {
				incrementSleepCount(assembly);

				if (getSleepCount(assembly) > 20) {
					toSleepingChecking.push_back(assembly);
				}
			}
			else {
				resetSleepCount(assembly);
			}
		}
	}

	changeAssemblyState(toSleepingChecking, Sim::SLEEPING_CHECKING);
}

void SleepStage::stepAssembliesSleepingChecking()
{
	static std::vector<Assembly*> toWake;
	static std::vector<Assembly*> toDeep;

	toWake.resize(0);
	toDeep.resize(0);

	for (AssemblySetIt it = sleepingChecking.begin(); it != sleepingChecking.end(); ++it) {
		Assembly* assembly = *it;

		Sim::AssemblyState state = computeAssemblyState(assembly);

		switch (state) {
		case Sim::AWAKE:
			toWake.push_back(assembly);
			break;

		case Sim::SLEEPING_DEEPLY:
			toDeep.push_back(assembly);
			break;
		}
	}

	changeAssemblyState(toWake, Sim::WAKE_PENDING);
	changeAssemblyState(toDeep, Sim::SLEEPING_DEEPLY);
}

void SleepStage::wakeEvent(Edge* e)
{
	for (int i = 0; i < 2; i++) {
		wakeEvent(e->getPrimitive(i)->getAssembly());
	}
}

void SleepStage::ContactList::fastAppend(Contact* contact)
{
	contact->steppingIndexFunc() = (int) entries.size();

	entries.push_back({contact, contact->getPrimitive(0), contact->getPrimitive(1), false});
}

void SleepStage::ContactList::fastRemove(Contact* contact)
{
	int index = contact->steppingIndexFunc();

	entries[index] = entries.back();
	entries[index].contact->steppingIndexFunc() = index;

	entries.pop_back();

	contact->steppingIndexFunc() = -1;
}

void SleepStage::ContactList::clearQuiet()
{
	for (Entry& entry : entries) {
		entry.quiet = false;
	}
}

void SleepStage::changeContactState(Contact* c, Sim::EdgeState newState)
{
	Sim::EdgeState currentState = c->getEdgeState();

	bool wasStepping = currentState == Sim::STEPPING;
	bool wasTouching = currentState == Sim::TOUCHING;
	bool desiredInStepping = newState == Sim::STEPPING;
	bool isTouching = newState == Sim::TOUCHING;

	if (wasStepping != desiredInStepping) {
		if (wasStepping) {
			steppingContacts.fastRemove(c);
		}
	}

	if (wasTouching != isTouching) {
		if (wasTouching) {
			touchingContacts.fastRemove(c);
		}
	}

	if (wasStepping != desiredInStepping) {
		if (desiredInStepping) {
			steppingContacts.fastAppend(c);
		}
	}

	if (wasTouching != isTouching) {
		if (isTouching) {
			touchingContacts.fastAppend(c);
		}
	}

	if (wasTouching != isTouching) {
		if (wasTouching) {
			getDownstreamWS()->onEdgeRemoving(c);
			numContactsInKernel--;
		}
		else {
			getDownstreamWS()->onEdgeAdded(c);
			numContactsInKernel++;
		}
	}

	if (currentState == Sim::STEPPING && newState == Sim::TOUCHING) {
		touchEvent(c);
	}
	else if (currentState == Sim::TOUCHING && newState == Sim::STEPPING) {
		wakeEvent(c);
	}

	c->setEdgeState(newState);

	updateWakeable(c);
}

void SleepStage::onEdgeRemoving(Edge* e)
{
	if (e->getEdgeType() == Edge::CONTACT) {
		if (e->getEdgeState() == Sim::TOUCHING_SLEEPING || e->getEdgeState() == Sim::TOUCHING) {
			wakeEvent(e);
		}

		if (e->getEdgeState() != Sim::SLEEPING) {
			changeContactState(static_cast<Contact*>(e), Sim::SLEEPING);
		}

		numContactsInStage--;
	}
	else if (e->getEdgeState() == Sim::SLEEPING) {
		wakeEvent(e);
	}
	else {
		changeJointState(static_cast<Joint*>(e), Sim::SLEEPING);
	}

	e->setEdgeState(Sim::UNDEFINED);
	e->removeFromStage(this);

	updateWakeable(e);
}

void SleepStage::wakeEdge(Edge* e)
{
	Sim::EdgeState state = e->getEdgeState();

	if (e->getEdgeType() == Edge::CONTACT) {
		if (state == Sim::TOUCHING_SLEEPING) {
			changeContactState(static_cast<Contact*>(e), Sim::TOUCHING);
		}
		else if (state == Sim::SLEEPING) {
			changeContactState(static_cast<Contact*>(e), Sim::STEPPING);
		}
	}
	else if (state == Sim::SLEEPING) {
		changeJointState(static_cast<Joint*>(e), Sim::STEPPING);
	}
}

void SleepStage::changeContactState(const std::vector<Contact*>& contacts, Sim::EdgeState newState)
{
	for (unsigned int i = 0; i < contacts.size(); i++) {
		changeContactState(contacts[i], newState);
	}
}

void SleepStage::stepContacts(ContactList& contacts, Sim::EdgeState listState)
{
	static std::vector<Contact*> toSleeping;
	static std::vector<Contact*> toStepping;
	static std::vector<Contact*> toTouching;
	static std::vector<Contact*> toTouchingSleeping;

	toSleeping.resize(0);
	toStepping.resize(0);
	toTouching.resize(0);
	toTouchingSleeping.resize(0);

	if (featureQueries != BlockBlockContact::getFeatureQueries()) {
		featureQueries = BlockBlockContact::getFeatureQueries();

		steppingContacts.clearQuiet();
		touchingContacts.clearQuiet();
	}

	WorkerPool& pool = WorkerPool::singleton();

	int numContacts = contacts.size();

	if (pool.getNumThreads() > 1 && numContacts >= 64) {
		enum ContactStep
		{
			STEP_DONE,
			STEP_CHANGED,
			STEP_DEFERRED,
			STEP_STALE,
		};

		static std::vector<char> contactSteps;
		static std::vector<char> contactStates;
		static std::vector<Contact::GeoPairRequests> contactRequests;
		static std::vector<int> staleContacts;

		contactSteps.resize(numContacts);
		contactStates.resize(numContacts);

		if ((int) contactRequests.size() < numContacts) {
			contactRequests.resize(numContacts);
		}

		std::atomic<int> matches(0);

		auto changedState = [this, listState](const ContactList::Entry& entry, bool touching) {
			Primitive* p0 = entry.p0;
			Primitive* p1 = entry.p1;

			bool moving = atLeastOneAssemblyMoving(p0->getAssembly(), p1->getAssembly());
			bool canCollide = !p0->getDragging() && p0->getCanCollide() && !p1->getDragging() && p1->getCanCollide();

			Sim::EdgeState state = computeContactState(moving, touching, canCollide, listState == Sim::TOUCHING);

			return state != listState ? state : Sim::UNDEFINED;
		};

		auto stepContact = [this, &contacts, &changedState](int i, int& blockMatches) {
			ContactList::Entry& entry = contacts[i];

			Primitive* p0 = entry.p0;
			Primitive* p1 = entry.p1;

			ContactStep step = STEP_DONE;
			Sim::EdgeState state = Sim::UNDEFINED;

			if (!throttling || !p0->getBody()->getCanThrottle() || !p1->getBody()->getCanThrottle()) {
				if (!p0->hasCurrentFastFuzzyExtents() || !p1->hasCurrentFastFuzzyExtents()) {
					step = STEP_STALE;
				}
				else if (entry.quiet && !Primitive::aaBoxCollide(*p0, *p1)) {
					state = changedState(entry, false);
				}
				else {
					Contact* c = entry.contact;

					if (c->stepConcurrent(uiStepId, contactRequests[i], blockMatches)) {
						step = STEP_DEFERRED;
					}
					else {
						entry.quiet = c->isQuiet();
					}

					state = changedState(entry, c->getComputedTouching());
				}
			}

			if (step == STEP_DONE && state != Sim::UNDEFINED) {
				step = STEP_CHANGED;
			}

			contactSteps[i] = (char) step;
			contactStates[i] = (char) state;
		};

		auto stepAll = [&stepContact, &matches](int begin, int end) {
			int blockMatches = 0;

			for (int i = begin; i < end; i++) {
				stepContact(i, blockMatches);
			}

			matches.fetch_add(blockMatches, std::memory_order_relaxed);
		};

		auto stepStale = [&stepContact, &matches](int begin, int end) {
			int blockMatches = 0;

			for (int i = begin; i < end; i++) {
				stepContact(staleContacts[i], blockMatches);
			}

			matches.fetch_add(blockMatches, std::memory_order_relaxed);
		};

		pool.parallelFor(numContacts, std::max(16, numContacts / (pool.getNumThreads() * 8)), stepAll);

		staleContacts.resize(0);

		for (int i = 0; i < numContacts; i++) {
			if (contactSteps[i] == STEP_STALE) {
				contacts[i].p0->getFastFuzzyExtents();
				contacts[i].p1->getFastFuzzyExtents();

				staleContacts.push_back(i);
			}
		}

		int numStale = (int) staleContacts.size();

		pool.parallelFor(numStale, std::max(16, numStale / (pool.getNumThreads() * 8)), stepStale);

		for (int i = 0; i < numContacts; i++) {
			if (contactSteps[i] == STEP_DONE) {
				continue;
			}

			ContactList::Entry& entry = contacts[i];

			Contact* c = entry.contact;

			if (contactSteps[i] == STEP_DEFERRED) {
				c->stepDeferred(contactRequests[i]);
				entry.quiet = c->isQuiet();
			}

			switch (contactStates[i]) {
			case Sim::SLEEPING:
				toSleeping.push_back(c);
				break;

			case Sim::TOUCHING_SLEEPING:
				toTouchingSleeping.push_back(c);
				break;

			case Sim::STEPPING:
				toStepping.push_back(c);
				break;

			case Sim::TOUCHING:
				toTouching.push_back(c);
				break;
			}
		}

		Contact::addContactPairMatches(matches);

		changeContactState(toSleeping, Sim::SLEEPING);
		changeContactState(toStepping, Sim::STEPPING);
		changeContactState(toTouching, Sim::TOUCHING);
		changeContactState(toTouchingSleeping, Sim::TOUCHING_SLEEPING);

		return;
	}

	for (int i = 0; i < contacts.size(); i++) {
		ContactList::Entry& entry = contacts[i];

		Contact* c = entry.contact;

		Primitive* p0 = entry.p0;
		Primitive* p1 = entry.p1;

		if (!throttling || !p0->getBody()->getCanThrottle() || !p1->getBody()->getCanThrottle()) {
			bool moving = atLeastOneAssemblyMoving(p0->getAssembly(), p1->getAssembly());

			bool touching = false;

			if (!entry.quiet || Primitive::aaBoxCollide(*p0, *p1)) {
				touching = c->step(uiStepId);
				entry.quiet = c->isQuiet();
			}

			bool canCollide = !p0->getDragging() && p0->getCanCollide() && !p1->getDragging() && p1->getCanCollide();

			Sim::EdgeState state = computeContactState(moving, touching, canCollide, listState == Sim::TOUCHING);

			if (state != listState) {
				switch (state) {
				case Sim::SLEEPING:
					toSleeping.push_back(c);
					break;

				case Sim::TOUCHING_SLEEPING:
					toTouchingSleeping.push_back(c);
					break;

				case Sim::STEPPING:
					toStepping.push_back(c);
					break;

				case Sim::TOUCHING:
					toTouching.push_back(c);
					break;
				}
			}
		}
	}

	changeContactState(toSleeping, Sim::SLEEPING);
	changeContactState(toStepping, Sim::STEPPING);
	changeContactState(toTouching, Sim::TOUCHING);
	changeContactState(toTouchingSleeping, Sim::TOUCHING_SLEEPING);
}

void SleepStage::wakeAssemblyAndNeighbors(Assembly* assembly, int recurseDepth)
{
	Sim::AssemblyState state = getState(assembly);

	if (state != Sim::ANCHORED) {
		if (state != Sim::AWAKE) {
			changeAssemblyState(assembly, Sim::AWAKE);
		}

		for (Primitive* p : assembly->getAssemblyPrimitives()) {
			const std::vector<Edge*>& wakeable = p->getWakeableEdges();

			if (wakeable.empty()) {
				continue;
			}

			Assembly* own = p->getAssembly();

			size_t begin = wakeEdges.size();

			wakeEdges.insert(wakeEdges.end(), wakeable.begin(), wakeable.end());

			size_t end = wakeEdges.size();

			for (size_t i = begin; i < end; i++) {
				Edge* edge = wakeEdges[i];

				if (edge->getWakeable() && own != edge->otherPrimitive(p)->getAssembly()) {
					wakeEdge(edge);

					if (isAffecting(edge)) {
						Assembly* other = assembly->otherAssembly(edge);

						if (recurseDepth > 0) {
							if (getState(other) != Sim::AWAKE) {
								wakeAssemblyAndNeighbors(other, recurseDepth - 1);
							}
						}
						else if (getState(other) == Sim::SLEEPING_DEEPLY) {
							changeAssemblyState(other, Sim::SLEEPING_CHECKING);
						}
					}
				}
			}

			wakeEdges.resize(begin);
		}
	}
}

void SleepStage::stepAssembliesRecursiveWakePending()
{
	static std::vector<Assembly*> toWake;

	toWake.resize(0);

	for (AssemblySetIt it = recursiveWakePending.begin(); it != recursiveWakePending.end(); ++it) {
		toWake.push_back(*it);
	}

	for (unsigned int i = 0; i < toWake.size(); i++) {
		Assembly* assembly = toWake[i];

		if (getState(assembly) != Sim::RECURSIVE_WAKE_PENDING) {
			changeAssemblyState(assembly, Sim::RECURSIVE_WAKE_PENDING);
		}

		wakeAssemblyAndNeighbors(assembly, 8);
	}
}

void SleepStage::stepAssembliesWakePending()
{
	static std::vector<Assembly*> toWake;

	toWake.resize(0);

	for (AssemblySetIt it = wakePending.begin(); it != wakePending.end(); ++it) {
		toWake.push_back(*it);
	}

	for (unsigned int i = 0; i < toWake.size(); i++) {
		wakeAssemblyAndNeighbors(toWake[i]);
	}
}

void SleepStage::stepWorld(int worldStepId, int _uiStepId, bool _throttling)
{
	throttling = _throttling;
	uiStepId = _uiStepId;

	{
		Profiling::Mark mark(*profilingWake, false);

		stepAssembliesRecursiveWakePending();
		stepAssembliesWakePending();
	}

	{
		Profiling::Mark mark(*profilingCollision, false);

		stepContacts(steppingContacts, Sim::STEPPING);

		stepJoints();

		stepAssembliesRecursiveWakePending();
		stepAssembliesWakePending();
	}

	{
		Profiling::Mark mark(*profilingSleep, false);

		stepAssembliesAwake();

		if (worldStepId % 4 == 0) {
			stepAssembliesSleepingChecking();
		}

		stepAssembliesWakePending();
	}

	stepContacts(touchingContacts, Sim::TOUCHING);

	stepAssembliesRecursiveWakePending();
	stepAssembliesWakePending();

	externalBodyForceAdded = false;
	getDownstream()->stepWorld(worldStepId, uiStepId, throttling);
}

} // namespace RBX
