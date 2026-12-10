#include "v8world/Primitive.h"

#include <algorithm>
#include <cstddef>

namespace RBX {

Edge::Edge(Primitive* prim0, Primitive* prim1)
	: prim0(prim0), prim1(prim1), edgeState(Sim::UNDEFINED), next0(nullptr), next1(nullptr), prev0(nullptr),
	  prev1(nullptr), listOrder(0), edgeListIndex(-1), wakeable(false)
{
}

void Edge::setWakeable(bool value)
{
	if (value != wakeable) {
		wakeable = value;

		for (Primitive* primitive : {prim0, prim1}) {
			std::vector<Edge*>& edges = primitive->wakeableEdges;

			std::vector<Edge*>::iterator it =
				std::lower_bound(edges.begin(), edges.end(), this, [](const Edge* edge, const Edge* other) {
					return edge->listOrder > other->listOrder;
				});

			if (value) {
				edges.insert(it, this);
			}
			else {
				edges.erase(it);
			}
		}
	}
}

void Edge::setPrimitive(int i, Primitive* p)
{
	if (i == 0) {
		prim0 = p;
	}
	else {
		prim1 = p;
	}
}

} // namespace RBX
