#include "v8kernel/Kernel.h"

#include "util/Profiling.h"
#include "util/WorkerPool.h"
#include "v8kernel/Body.h"
#include "v8kernel/Connector.h"
#include "v8kernel/Constants.h"
#include "v8kernel/KernelData.h"
#include "v8kernel/Point.h"

#include <algorithm>
#include <cstddef>

namespace RBX {

int Kernel::numKernels = 0;

int Kernel::numConnectors() const
{
	return kernelData->connectors.size();
}

float Kernel::connectorSpringEnergy() const
{
	float springPotential = 0.0f;

	for (int i = 0; i < kernelData->connectors.size(); ++i) {
		springPotential += kernelData->connectors[i]->potentialEnergy();
	}

	return springPotential;
}

int Kernel::numBodies() const
{
	return kernelData->bodies.size();
}

int Kernel::numPoints() const
{
	return kernelData->points.size();
}

float Kernel::bodyKineticEnergy() const
{
	float kineticEnergy = 0.0f;

	for (int i = 0; i < kernelData->bodies.size(); ++i) {
		kineticEnergy += kernelData->bodies[i]->kineticEnergy();
	}

	return kineticEnergy;
}

void Kernel::insertConnector(Connector* c)
{
	kernelData->connectors.fastAppend(c);
}

void Kernel::insertConnector2ndPass(Connector* c)
{
	kernelData->connectors2ndPass.fastAppend(c);
}

void Kernel::removeConnector(Connector* c)
{
	realTimeConnectors.resize(0, false);

	kernelData->connectors.fastRemove(c);
}

void Kernel::removeConnector2ndPass(Connector* c)
{
	kernelData->connectors2ndPass.fastRemove(c);
}

void Kernel::stepWorld(int worldStepId, int uiStepId, bool throttling)
{
	KernelData* data = kernelData;

	inStepCode = true;

	Profiling::Mark mark(*profilingKernel, false);

	float dt = Constants::kernelDt();
	int kernelSteps = Constants::kernelStepsPerWorldStep();

	if (throttling) {
		realTimeConnectors.resize(0, false);

		for (int i = 0; i < data->connectors.size(); ++i) {
			if (!data->connectors[i]->canThrottle()) {
				realTimeConnectors.append(data->connectors[i]);
			}
		}
	}

	const G3D::Array<Connector*>& stepConnectors = throttling ? realTimeConnectors : data->connectors.underlyingArray();

	if (WorkerPool::singleton().getNumThreads() > 1 && stepConnectors.size() + data->bodies.size() >= 64 &&
		buildSchedule(stepConnectors)) {
		stepParallel(stepConnectors, dt, kernelSteps, throttling);

		inStepCode = false;

		return;
	}

	for (int step = 0; step < kernelSteps; ++step) {
		for (int i = 0; i < data->points.size(); ++i) {
			data->points[i]->step();
		}

		if (throttling) {
			for (int i = 0; i < realTimeConnectors.size(); ++i) {
				realTimeConnectors[i]->computeForce(dt, throttling);
			}
		}
		else {
			for (int i = 0; i < data->connectors.size(); ++i) {
				data->connectors[i]->computeForce(dt, false);
			}
		}

		for (int i = 0; i < data->points.size(); ++i) {
			data->points[i]->forceToBody();
		}

		for (int i = 0; i < data->connectors2ndPass.size(); ++i) {
			data->connectors2ndPass[i]->computeForce(dt, throttling);
		}

		for (int i = 0; i < data->bodies.size(); ++i) {
			data->bodies[i]->step(dt, throttling);
		}
	}

	inStepCode = false;
}

bool Kernel::buildSchedule(const G3D::Array<Connector*>& stepConnectors)
{
	KernelData* data = kernelData;

	int numBodies = data->bodies.size();
	int numPoints = data->points.size();
	int numConnectors = stepConnectors.size();

	data->targets.resize(numBodies);
	data->staticTargets.clear();

	for (int i = 0; i < numBodies; ++i) {
		data->targets[i] = data->bodies[i];
	}

	auto targetOf = [data](Body* body) {
		Body* root = body->getRoot();

		if (root->inKernel()) {
			return root->getKernelIndex();
		}

		auto [it, inserted] = data->staticTargets.try_emplace(root, (int) data->targets.size());

		if (inserted) {
			data->targets.push_back(root);
		}

		return it->second;
	};

	data->connectorTargets.resize(numConnectors * 2);

	for (int i = 0; i < numConnectors; ++i) {
		Connector* c = stepConnectors[i];

		Body* body0;
		Body* body1;

		switch (c->getKernelType()) {
		case Connector::CONTACT_CONNECTOR:
			body0 = static_cast<ContactConnector*>(c)->getBody(0);
			body1 = static_cast<ContactConnector*>(c)->getBody(1);
			break;

		case Connector::ROTATE_CONNECTOR:
			body0 = static_cast<RotateConnector*>(c)->getBody(0);
			body1 = static_cast<RotateConnector*>(c)->getBody(1);
			break;

		case Connector::POINT_TO_POINT_CONNECTOR:
		case Connector::NORMAL_BREAK_CONNECTOR:
			data->connectorTargets[i * 2] = static_cast<PointToPointBreakConnector*>(c)->getPoint(0)->getKernelIndex();
			data->connectorTargets[i * 2 + 1] =
				static_cast<PointToPointBreakConnector*>(c)->getPoint(1)->getKernelIndex();
			continue;

		default:
			return false;
		}

		data->connectorTargets[i * 2] = targetOf(body0);
		data->connectorTargets[i * 2 + 1] = targetOf(body1);
	}

	data->pointTargets.resize(numPoints);

	for (int i = 0; i < numPoints; ++i) {
		data->pointTargets[i] = targetOf(data->points[i]->getBody());
	}

	int numTargets = (int) data->targets.size();

	data->targetConnectorStart.assign(numTargets + 1, 0);
	data->targetPointStart.assign(numTargets + 1, 0);
	data->targetBodyStart.assign(numTargets + 1, 0);
	data->pointConnectorStart.assign(numPoints + 1, 0);
	data->pointSlots.resize(numPoints);

	for (int i = 0; i < numPoints; ++i) {
		data->targetPointStart[data->pointTargets[i] + 1]++;
	}

	for (int i = 0; i < numTargets; ++i) {
		data->targetPointStart[i + 1] += data->targetPointStart[i];
	}

	data->targetPoints.resize(numPoints);

	for (int i = 0; i < numPoints; ++i) {
		int slot = data->targetPointStart[data->pointTargets[i]]++;

		data->targetPoints[slot] = data->points[i];
		data->pointSlots[i] = slot;
	}

	for (int i = numTargets; i > 0; --i) {
		data->targetPointStart[i] = data->targetPointStart[i - 1];
	}

	data->targetPointStart[0] = 0;

	for (int i = 0; i < numConnectors; ++i) {
		int t0 = data->connectorTargets[i * 2];
		int t1 = data->connectorTargets[i * 2 + 1];

		switch (stepConnectors[i]->getKernelType()) {
		case Connector::POINT_TO_POINT_CONNECTOR:
		case Connector::NORMAL_BREAK_CONNECTOR:
			data->pointConnectorStart[data->pointSlots[t0] + 1]++;

			if (t1 != t0) {
				data->pointConnectorStart[data->pointSlots[t1] + 1]++;
			}
			break;

		default:
			data->targetConnectorStart[t0 + 1]++;

			if (t1 != t0) {
				data->targetConnectorStart[t1 + 1]++;
			}

			for (int side = 0; side < 2; ++side) {
				int t = side == 0 ? t0 : t1;

				if (t < numBodies) {
					data->targetBodyStart[t + 1]++;
				}
			}
			break;
		}
	}

	for (int i = 0; i < numTargets; ++i) {
		data->targetConnectorStart[i + 1] += data->targetConnectorStart[i];
		data->targetBodyStart[i + 1] += data->targetBodyStart[i];
	}

	for (int i = 0; i < numPoints; ++i) {
		data->pointConnectorStart[i + 1] += data->pointConnectorStart[i];
	}

	data->targetConnectors.resize(data->targetConnectorStart[numTargets]);
	data->targetBodies.resize(data->targetBodyStart[numTargets]);
	data->pointConnectors.resize(data->pointConnectorStart[numPoints]);

	for (int i = 0; i < numConnectors; ++i) {
		Connector* c = stepConnectors[i];

		int t0 = data->connectorTargets[i * 2];
		int t1 = data->connectorTargets[i * 2 + 1];

		switch (c->getKernelType()) {
		case Connector::POINT_TO_POINT_CONNECTOR:
		case Connector::NORMAL_BREAK_CONNECTOR:
			data->pointConnectors[data->pointConnectorStart[data->pointSlots[t0]]++] = c;

			if (t1 != t0) {
				data->pointConnectors[data->pointConnectorStart[data->pointSlots[t1]]++] = c;
			}
			break;

		default: {
			data->targetConnectors[data->targetConnectorStart[t0]++] = c;

			if (t1 != t0) {
				data->targetConnectors[data->targetConnectorStart[t1]++] = c;
			}

			for (int side = 0; side < 2; ++side) {
				int t = side == 0 ? t0 : t1;

				Body* body = c->getKernelType() == Connector::CONTACT_CONNECTOR
								 ? static_cast<ContactConnector*>(c)->getBody(side)
								 : static_cast<RotateConnector*>(c)->getBody(side);

				if (t < numBodies) {
					data->targetBodies[data->targetBodyStart[t]++] = body;
				}
				else {
					body->getPV();
				}
			}
			break;
		}
		}
	}

	for (int i = numTargets; i > 0; --i) {
		data->targetConnectorStart[i] = data->targetConnectorStart[i - 1];
		data->targetBodyStart[i] = data->targetBodyStart[i - 1];
	}

	data->targetConnectorStart[0] = 0;
	data->targetBodyStart[0] = 0;

	for (int i = numPoints; i > 0; --i) {
		data->pointConnectorStart[i] = data->pointConnectorStart[i - 1];
	}

	data->pointConnectorStart[0] = 0;

	return true;
}

void Kernel::stepTargetPoints(int target)
{
	KernelData* data = kernelData;

	for (int i = data->targetBodyStart[target]; i < data->targetBodyStart[target + 1]; ++i) {
		data->targetBodies[i]->getPV();
	}

	for (int i = data->targetPointStart[target]; i < data->targetPointStart[target + 1]; ++i) {
		data->targetPoints[i]->step();
	}
}

void Kernel::applyTargetForces(int target)
{
	KernelData* data = kernelData;

	Body* root = data->targets[target];

	for (int i = data->targetConnectorStart[target]; i < data->targetConnectorStart[target + 1]; ++i) {
		Connector* c = data->targetConnectors[i];

		if (c->getKernelType() == Connector::CONTACT_CONNECTOR) {
			static_cast<ContactConnector*>(c)->forceToRoot(root);
		}
		else {
			static_cast<RotateConnector*>(c)->torqueToRoot(root);
		}
	}

	for (int i = data->targetPointStart[target]; i < data->targetPointStart[target + 1]; ++i) {
		Point* point = data->targetPoints[i];

		for (int j = data->pointConnectorStart[i]; j < data->pointConnectorStart[i + 1]; ++j) {
			static_cast<PointToPointBreakConnector*>(data->pointConnectors[j])->forceToPoint(point);
		}

		point->forceToBody();
	}
}

void Kernel::stepTargetBody(int target, float dt, bool throttling, bool last)
{
	KernelData* data = kernelData;

	if (target < data->bodies.size()) {
		Body* body = data->bodies[target];

		body->step(dt, throttling);

		if (last) {
			body->updateBranchPV();
		}
	}

	if (!last) {
		stepTargetPoints(target);
	}
}

void Kernel::stepParallel(const G3D::Array<Connector*>& stepConnectors, float dt, int kernelSteps, bool throttling)
{
	KernelData* data = kernelData;
	WorkerPool& pool = WorkerPool::singleton();

	int numTargets = (int) data->targets.size();
	int numConnectors = stepConnectors.size();
	int threads = pool.getNumThreads();

	int targetBlock = std::max(8, numTargets / (threads * 32));
	int connectorBlock = std::max(16, numConnectors / (threads * 32));

	bool secondPass = data->connectors2ndPass.size() > 0;
	bool last = false;

	auto stepPoints = [this](int begin, int end) {
		for (int t = begin; t < end; ++t) {
			stepTargetPoints(t);
		}
	};

	auto computeForces = [&stepConnectors, dt](int begin, int end) {
		for (int i = begin; i < end; ++i) {
			Connector* c = stepConnectors[i];

			switch (c->getKernelType()) {
			case Connector::CONTACT_CONNECTOR:
				static_cast<ContactConnector*>(c)->computeAppliedForce(dt);
				break;

			case Connector::ROTATE_CONNECTOR:
				static_cast<RotateConnector*>(c)->computeAppliedTorque();
				break;

			case Connector::POINT_TO_POINT_CONNECTOR:
				static_cast<PointToPointBreakConnector*>(c)->computeAppliedForce();
				break;

			default:
				static_cast<NormalBreakConnector*>(c)->computeAppliedForce();
				break;
			}
		}
	};

	auto applyForces = [this](int begin, int end) {
		for (int t = begin; t < end; ++t) {
			applyTargetForces(t);
		}
	};

	auto stepBodies = [this, dt, throttling, &last](int begin, int end) {
		for (int t = begin; t < end; ++t) {
			stepTargetBody(t, dt, throttling, last);
		}
	};

	auto applyAndStepBodies = [this, dt, throttling, &last](int begin, int end) {
		for (int t = begin; t < end; ++t) {
			applyTargetForces(t);
			stepTargetBody(t, dt, throttling, last);
		}
	};

	pool.parallelFor(numTargets, targetBlock, stepPoints);

	for (int step = 0; step < kernelSteps; ++step) {
		last = step == kernelSteps - 1;

		pool.parallelFor(numConnectors, connectorBlock, computeForces);

		if (secondPass) {
			pool.parallelFor(numTargets, targetBlock, applyForces);

			for (int i = 0; i < data->connectors2ndPass.size(); ++i) {
				data->connectors2ndPass[i]->computeForce(dt, throttling);
			}

			pool.parallelFor(numTargets, targetBlock, stepBodies);
		}
		else {
			pool.parallelFor(numTargets, targetBlock, applyAndStepBodies);
		}
	}
}

void Kernel::insertBody(Body* b)
{
	kernelData->bodies.fastAppend(b);
}

void Kernel::removeBody(Body* b)
{
	kernelData->bodies.fastRemove(b);
}

void Kernel::removePoint(Point* p)
{
	kernelData->points.fastRemove(p);
}

Point* Kernel::newPoint(Body* _body, const Vector3& worldPos)
{
	Point* point = new Point(_body);

	point->setWorldPos(worldPos);

	for (int i = 0; i < kernelData->points.size(); ++i) {
		Point* other = kernelData->points[i];

		if (Point::sameBodyAndOffset(point, other)) {
			kernelData->points[i]->numOwners++;
			delete point;

			return kernelData->points[i];
		}
	}

	kernelData->points.fastAppend(point);

	return point;
}

void Kernel::deletePoint(Point* _point)
{
	if (_point != nullptr) {

		if (--_point->numOwners == 0) {
			removePoint(_point);
			delete _point;
		}
	}
}

Kernel::~Kernel()
{
	numKernels--;

	delete kernelData;
}

Kernel* Kernel::getKernel()
{
	return this;
}

Kernel::Kernel(IStage* upstream)
	: IStage(upstream, nullptr), inStepCode(false), kernelData(new KernelData()), maxBodies(0), maxPoints(0),
	  maxConnectors(0), profilingKernel(new Profiling::CodeProfiler("Kernel"))
{
	numKernels++;
}

} // namespace RBX
