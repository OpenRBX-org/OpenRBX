#ifndef V8KERNEL_KERNELDATA_H
#define V8KERNEL_KERNELDATA_H

#include "util/IndexArray.h"
#include "v8kernel/Body.h"
#include "v8kernel/Connector.h"
#include "v8kernel/Point.h"

#include <unordered_map>
#include <vector>

namespace RBX {

class KernelData
{
public:
	KernelData() {}

	IndexArray<Body, &Body::getKernelIndex> bodies;
	IndexArray<Point, &Point::getKernelIndex> points;
	IndexArray<Connector, &Connector::getKernelIndex> connectors;
	IndexArray<Connector, &Connector::getKernelIndex> connectors2ndPass;

	std::vector<Body*> targets;
	std::unordered_map<Body*, int> staticTargets;
	std::vector<int> connectorTargets;
	std::vector<int> pointTargets;
	std::vector<int> pointSlots;
	std::vector<int> targetConnectorStart;
	std::vector<Connector*> targetConnectors;
	std::vector<int> targetPointStart;
	std::vector<Point*> targetPoints;
	std::vector<int> pointConnectorStart;
	std::vector<Connector*> pointConnectors;
	std::vector<int> targetBodyStart;
	std::vector<Body*> targetBodies;

	~KernelData() = default;
};

} // namespace RBX

#endif // V8KERNEL_KERNELDATA_H
