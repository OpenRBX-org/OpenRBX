#include "v8world/Contact.h"

#include "util/Math.h"
#include "util/StlExtra.h"
#include "v8kernel/Body.h"
#include "v8kernel/Connector.h"
#include "v8kernel/Constants.h"
#include "v8kernel/Kernel.h"
#include "v8world/Block.h"
#include "v8world/Primitive.h"

#include <algorithm>

namespace RBX {

int Contact::contactPairMatches;
int Contact::contactPairMisses;

int BlockBlockContact::featureQueries;

Contact::Contact(Primitive* p0, Primitive* p1)
	: Edge(p0, p1), lastContactStep(-1), steppingIndex(-1), jointK(0), elasticJointK(0), kFriction(0),
	  computedTouching(false), applyDeferred(false), newTouch(false)
{
}

bool Contact::step(int uiStepId)
{
	GeoPairRequests requests;

	bool touching = computeContact(requests);

	applyContact(touching, requests);

	if (touching) {
		if (lastContactStep == -1) {
			Primitive::onNewTouch(getPrimitive(0), getPrimitive(1));
		}

		lastContactStep = uiStepId;
	}
	else {
		if (lastContactStep < uiStepId) {
			lastContactStep = -1;
		}
	}

	return touching;
}

bool Contact::stepConcurrent(int uiStepId, GeoPairRequests& requests, int& matches)
{
	computedTouching = computeContact(requests);
	applyDeferred = !tryApplyContact(computedTouching, requests, matches);
	newTouch = false;

	if (computedTouching) {
		newTouch = lastContactStep == -1;
		lastContactStep = uiStepId;
	}
	else {
		if (lastContactStep < uiStepId) {
			lastContactStep = -1;
		}
	}

	return applyDeferred || newTouch;
}

void Contact::stepDeferred(const GeoPairRequests& requests)
{
	if (applyDeferred) {
		applyContact(computedTouching, requests);
	}

	if (newTouch) {
		Primitive::onNewTouch(getPrimitive(0), getPrimitive(1));
	}
}

bool Contact::computeIsAdjacent(float spaceAllowed)
{
	if (computeIsColliding(spaceAllowed)) {
		return false;
	}

	return computeIsColliding(-spaceAllowed);
}

void Contact::deleteConnector(ContactConnector*& c)
{
	if (c != nullptr) {
		getKernel()->removeConnector(c);

		delete c;

		c = nullptr;
	}
}

ContactConnector* Contact::createConnector()
{
	ContactConnector* connector = new ContactConnector(jointK, elasticJointK, kFriction);

	getKernel()->insertConnector(connector);

	return connector;
}

bool BallBallContact::computeIsColliding(float overlapIgnored)
{
	float r0 = getPrimitive(0)->getGeometry()->getRadius();
	float r1 = getPrimitive(1)->getGeometry()->getRadius();

	const Vector3& p0 = getPrimitive(0)->getBody()->getPV().position.translation;
	const Vector3& p1 = getPrimitive(1)->getBody()->getPV().position.translation;

	float dx = p1.x - p0.x;
	float dy = p1.y - p0.y;
	float dz = p1.z - p0.z;

	float radiusSum = r0 + r1;

	if (radiusSum > std::max(fabsf(dx), std::max(fabsf(dy), fabsf(dz)))) {
		return sqrtf(dx * dx + dy * dy + dz * dz) < radiusSum - overlapIgnored;
	}

	return false;
}

bool BallBallContact::computeContact(GeoPairRequests&)
{
	return BallBallContact::computeIsColliding(0.0f);
}

void BallBallContact::applyContact(bool touching, const GeoPairRequests&)
{
	if (touching) {

		if (inKernel()) {

			if (ballBallConnector == nullptr) {
				ballBallConnector = createConnector();
			}

			Ball* ball1 = ball(1);
			Ball* ball0 = ball(0);

			ContactConnector* connector = ballBallConnector;

			Body* body1 = getBody(1);
			Body* body0 = getBody(0);

			float radius0 = ball0->getRadius();
			float radius1 = ball1->getRadius();

			connector->setBallBall(body0, body1, radius0, radius0 + radius1);
		}

		return;
	}

	deleteAllConnectors();
}

bool BallBallContact::tryApplyContact(bool touching, const GeoPairRequests&, int&)
{
	if (touching) {

		if (inKernel()) {

			if (ballBallConnector == nullptr) {
				return false;
			}

			float radius0 = ball(0)->getRadius();
			float radius1 = ball(1)->getRadius();

			ballBallConnector->setBallBall(getBody(0), getBody(1), radius0, radius0 + radius1);
		}

		return true;
	}

	return ballBallConnector == nullptr;
}

bool BallBlockContact::computeIsColliding(
	int& onBorder, G3D::Vector3int16& clip, Vector3& projectionInBlock, float overlapIgnored
)
{
	if (Primitive::aaBoxCollide(*getPrimitive(0), *getPrimitive(1))) {

		Body* ballBody = getPrimitive(0)->getBody();
		Body* blockBody = getPrimitive(1)->getBody();

		const PV& ballPV = ballBody->getPV();
		const PV& blockPV = blockBody->getPV();

		Vector3 blockToBall = ballPV.position.translation - blockPV.position.translation;

		projectionInBlock = blockPV.position.rotation.transpose() * blockToBall;

		((Block*) getPrimitive(1)->getGeometry())->projectToFace(projectionInBlock, clip, onBorder);

		Vector3 blockPtWorld = blockPV.position.pointToWorldSpace(projectionInBlock);

		return (blockPtWorld - ballPV.position.translation).magnitude() <
			   getPrimitive(0)->getGeometry()->getRadius() - overlapIgnored;
	}

	return false;
}

bool BallBlockContact::computeContact(GeoPairRequests&)
{
	int onBorder;
	Vector3int16 clip;
	Vector3 projectionInBlock(0, 0, 0);

	if (computeIsColliding(onBorder, clip, projectionInBlock, 0.0f)) {

		if (inKernel()) {
			pairType = onBorder != 0 ? block()->getBallBlockInfo(onBorder, clip, offset, normalID)
									 : block()->getBallInsideInfo(projectionInBlock, offset, normalID);
		}

		return true;
	}

	return false;
}

void BallBlockContact::applyContact(bool touching, const GeoPairRequests&)
{
	if (touching) {

		if (inKernel()) {

			if (ballBlockConnector == nullptr) {
				ballBlockConnector = createConnector();
			}

			ballBlockConnector->setBallBlock(getBody(0), getBody(1), ball()->getRadius(), offset, normalID, pairType);
		}

		return;
	}

	deleteAllConnectors();
}

bool BallBlockContact::tryApplyContact(bool touching, const GeoPairRequests&, int&)
{
	if (touching) {

		if (inKernel()) {

			if (ballBlockConnector == nullptr) {
				return false;
			}

			ballBlockConnector->setBallBlock(getBody(0), getBody(1), ball()->getRadius(), offset, normalID, pairType);
		}

		return true;
	}

	return ballBlockConnector == nullptr;
}

namespace {

struct FreeBlocks
{
	static const int capacity = 0x4000;

	void* first = nullptr;
	int count = 0;

	~FreeBlocks()
	{
		while (first != nullptr) {
			void* next = *static_cast<void**>(first);

			::operator delete(first);

			first = next;
		}
	}
};

thread_local FreeBlocks freeBlocks;

} // namespace

void* BlockBlockContact::operator new(size_t size)
{
	void* block = freeBlocks.first;

	if (block == nullptr) {
		return ::operator new(size);
	}

	freeBlocks.first = *static_cast<void**>(block);
	freeBlocks.count--;

	return block;
}

void BlockBlockContact::operator delete(void* block)
{
	if (freeBlocks.count == FreeBlocks::capacity) {
		::operator delete(block);

		return;
	}

	*static_cast<void**>(block) = freeBlocks.first;

	freeBlocks.first = block;
	freeBlocks.count++;
}

bool BlockBlockContact::getBestPlaneEdge(bool& planeContact, float overlapIgnored)
{
	float bestPlaneLength = Math::inf();
	float bestEdgeLength = Math::inf();
	float lastPlaneLength = Math::inf();

	int lastFeature[2] = {feature[0], feature[1]};

	bool checkLastFeature = (lastFeature[0] >= 0 && lastFeature[0] < 6) || (lastFeature[1] >= 0 && lastFeature[1] < 6);

	for (int i = separatingBodyId; i < separatingBodyId + 2; i++) {

		int baseId = i % 2;
		int i1 = (i + 1) % 2;

		const CoordinateFrame& cBase = getBody(baseId)->getCoordinateFrame();
		const CoordinateFrame& cTest = getBody(i1)->getCoordinateFrame();

		const Vector3& eBase = block(baseId)->getExtent();
		const Vector3& eTest = block(i1)->getExtent();

		Vector3 pTestInBase = cBase.pointToObjectSpace(cTest.translation);

		for (int testId = separatingAxisId; testId < separatingAxisId + 3; testId++) {

			int j = testId % 3;

			Vector3 eBaseInTest = cBase.rotation.getColumn(j) * cTest.rotation;

			float length = fabsf(eBaseInTest.y * eTest.y) + fabsf(eBaseInTest.x * eTest.x) +
						   fabsf(eBaseInTest.z * eTest.z) + eBase[j] - fabsf(pTestInBase[j]);

			if (!(length > overlapIgnored)) {
				separatingBodyId = baseId;
				separatingAxisId = j;

				return false;
			}

			if (checkLastFeature) {
				if (lastFeature[baseId] % 3 == j) {
					lastPlaneLength = length;
				}
			}

			if (length < bestPlaneLength) {
				bestPlaneLength = length;

				feature[baseId] = pTestInBase[j] > 0 ? j : j + 3;
				feature[i1] = -1;

				separatingBodyId = baseId;
				separatingAxisId = j;

				planeContact = true;
			}
		}
	}

	if (checkLastFeature && (feature[0] != lastFeature[0] || feature[1] != lastFeature[1]) &&
		!(bestPlaneLength * 1.01f < lastPlaneLength)) {

		bestPlaneLength = lastPlaneLength;

		feature[0] = lastFeature[0];
		feature[1] = lastFeature[1];
	}

	const CoordinateFrame& c0 = getBody(0)->getCoordinateFrame();
	const CoordinateFrame& c1 = getBody(1)->getCoordinateFrame();

	const Vector3& extent0 = block(0)->getExtent();
	const Vector3& extent1 = block(1)->getExtent();

	Vector3 p0p1 = c1.translation - c0.translation;

	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {

			Vector3 crossAxis = c0.rotation.getColumn(i).cross(c1.rotation.getColumn(j));

			if (crossAxis.unitize() <= 0.001f) {
				return planeContact;
			}

			float p0p1inCrossAxis = p0p1.dot(crossAxis);

			Vector3 crossInBase = crossAxis * c0.rotation;
			Vector3 crossInTest = crossAxis * c1.rotation;

			float length = fabsf(crossInBase.x * extent0.x) + fabsf(crossInBase.y * extent0.y) +
						   fabsf(crossInBase.z * extent0.z) + fabsf(crossInTest.x * extent1.x) +
						   fabsf(crossInTest.y * extent1.y) + fabsf(crossInTest.z * extent1.z) - fabsf(p0p1inCrossAxis);

			if (!(length > overlapIgnored)) {
				return false;
			}

			if (length < bestEdgeLength) {
				bestEdgeLength = length;

				if (length * 10.0f < bestPlaneLength) {

					if (p0p1inCrossAxis > 0) {
						feature[0] = block(0)->getClosestEdge(c0.rotation, (NormalId) i, crossAxis) + 6;
						feature[1] = block(1)->getClosestEdge(c1.rotation, (NormalId) j, -crossAxis) + 6;
					}
					else {
						Vector3 negCrossAxis = -crossAxis;

						feature[0] = block(0)->getClosestEdge(c0.rotation, (NormalId) i, negCrossAxis) + 6;
						feature[1] = block(1)->getClosestEdge(c1.rotation, (NormalId) j, crossAxis) + 6;
					}

					planeContact = false;
				}
			}
		}
	}

	return true;
}

void Contact::onPrimitiveContactParametersChanged()
{
	Primitive* prim0 = getPrimitive(0);
	Primitive* prim1 = getPrimitive(1);

	kFriction = std::min(prim0->getFriction(), prim1->getFriction());

	float elasticity = std::min(prim0->getElasticity(), prim1->getElasticity());

	jointK = std::min(prim0->getJointK(), prim1->getJointK());

	elasticJointK = Constants::getElasticMultiplier(elasticity) * jointK;
}

bool BallBlockContact::computeIsColliding(float overlapIgnored)
{
	int onBorder;
	Vector3int16 clip(0, 0, 0);
	Vector3 projectionInBlock(0, 0, 0);

	return computeIsColliding(onBorder, clip, projectionInBlock, overlapIgnored);
}

bool BlockBlockContact::computeIsColliding(float overlapIgnored)
{
	if (Primitive::aaBoxCollide(*getPrimitive(0), *getPrimitive(1))) {

		bool temp;

		featureQueries++;

		return getBestPlaneEdge(temp, overlapIgnored);
	}

	return false;
}

bool BlockBlockContact::isQuiet() const
{
	return connectors.empty() && matched.empty() && feature[0] == -1 && feature[1] == -1 && lastContactStep == -1;
}

void BlockBlockContact::deleteAllConnectors()
{
	for (unsigned int i = 0; i < connectors.size(); i++) {
		deleteConnector(connectors[i]);
	}

	connectors.resize(0);
	matched.resize(0);
}

void BlockBlockContact::deleteUnmatchedConnectors()
{
	for (int i = connectors.size() - 1; i >= 0; i--) {

		if (!matched[i]) {

			ContactConnector* c = connectors[i];

			fastRemoveIndex(connectors, i);
			fastRemoveIndex(matched, i);

			deleteConnector(c);
		}
	}
}

ContactConnector* BlockBlockContact::matchContactConnector(
	Body* b0, Body* b1, GeoPairType _pairType, int param0, int param1
)
{
	for (unsigned int i = 0; i < matched.size(); i++) {

		if (!matched[i]) {

			if (connectors[i]->match(b0, b1, _pairType, param0, param1)) {

				matched[i] = true;

				contactPairMatches++;

				return connectors[i];
			}
		}
	}

	contactPairMisses++;

	ContactConnector* c = createConnector();

	connectors.push_back(c);
	matched.push_back(true);

	return c;
}

void BlockBlockContact::getRequestMatch(
	const GeoPairRequest& request, Body*& b0, Body*& b1, GeoPairType& pairType, int& param0, int& param1
)
{
	b0 = getBody(request.body0);
	b1 = getBody(request.body1);

	switch (request.type) {
	case REQUEST_EDGE_EDGE:
		pairType = EDGE_EDGE_PAIR;
		param0 = block(request.body0)->getEdgeNormal(request.id0);
		param1 = block(request.body1)->getEdgeNormal(request.id1);
		break;

	case REQUEST_POINT_PLANE:
		pairType = POINT_PLANE_PAIR;
		param0 = request.id0;
		param1 = request.id2;
		break;

	default:
		pairType = EDGE_EDGE_PLANE_PAIR;
		param0 = block(request.body0)->getEdgeNormal(request.id0);
		param1 = block(request.body1)->getEdgeNormal(request.id1);
		break;
	}
}

void BlockBlockContact::loadGeoPair(const GeoPairRequest& request, ContactConnector* c)
{
	switch (request.type) {
	case REQUEST_EDGE_EDGE: {
		NormalId normalID0 = block(request.body0)->getEdgeNormal(request.id0);
		NormalId normalID1 = block(request.body1)->getEdgeNormal(request.id1);

		c->setEdgeEdge(
			getBody(request.body0),
			getBody(request.body1),
			block(request.body0)->getEdgeVertex(request.id0),
			block(request.body1)->getEdgeVertex(request.id1),
			normalID0,
			normalID1
		);
		break;
	}

	case REQUEST_POINT_PLANE: {
		NormalId pointFaceID = (NormalId) request.id1;
		NormalId planeFaceID = (NormalId) request.id2;

		c->setPointPlane(
			getBody(request.body0),
			getBody(request.body1),
			block(request.body0)->getFaceVertex(pointFaceID, request.id0),
			block(request.body1)->getFaceVertex(planeFaceID, 0),
			request.id0,
			planeFaceID
		);
		break;
	}

	default: {
		NormalId normalID0 = block(request.body0)->getEdgeNormal(request.id0);
		NormalId normalID1 = block(request.body1)->getEdgeNormal(request.id1);

		c->setEdgeEdgePlane(
			getBody(request.body0),
			getBody(request.body1),
			block(request.body0)->getEdgeVertex(request.id0),
			block(request.body1)->getEdgeVertex(request.id1),
			normalID0,
			normalID1,
			planeID,
			block(request.body0)->getGridSize()[normalID0 % 3]
		);
		break;
	}
	}
}

int BlockBlockContact::intersectRectQuad(GeoPairRequests& requests, Vector2& planeRect, Vector2 (&otherQuad)[4])
{
	bool rectCrossQuad[4][4];

	int found;

	bool quadIn[4] = {true, true, true, true};

	found = 0;

	for (int i = 3; i >= 0; i--) {

		if (otherQuad[i].y <= planeRect.y) {
			rectCrossQuad[0][i] = true;
		}
		else {
			rectCrossQuad[0][i] = false;
			quadIn[i] = false;
		}

		if (otherQuad[i].x >= -planeRect.x) {
			rectCrossQuad[1][i] = true;
		}
		else {
			rectCrossQuad[1][i] = false;
			quadIn[i] = false;
		}

		if (otherQuad[i].y >= -planeRect.y) {
			rectCrossQuad[2][i] = true;
		}
		else {
			rectCrossQuad[2][i] = false;
			quadIn[i] = false;
		}

		if (otherQuad[i].x <= planeRect.x) {
			rectCrossQuad[3][i] = true;
		}
		else {
			rectCrossQuad[3][i] = false;
			quadIn[i] = false;
		}
	}

	for (int i = 3; i >= 0; i--) {
		if (quadIn[i]) {
			addRequest(requests, REQUEST_POINT_PLANE, bOther, bPlane, i, otherPlaneID, planeID);

			found++;
		}
	}

	if (found == 4) {
		return 4;
	}

	bool quadCrossRect[4][4];
	bool rectIn[4] = {true, true, true, true};

	Vector2 rect[4];

	rect[0] = Vector2(planeRect.x, planeRect.y);
	rect[1] = Vector2(-planeRect.x, planeRect.y);
	rect[2] = Vector2(-planeRect.x, -planeRect.y);
	rect[3] = Vector2(planeRect.x, -planeRect.y);

	for (int i = 3; i >= 0; i--) {

		Vector2 quadEdge = otherQuad[(i + 3) % 4] - otherQuad[i];

		for (int j = 0; j < 4; j++) {

			Vector2 rectToQuad = rect[j] - otherQuad[i];

			if (rectToQuad.y * quadEdge.x - quadEdge.y * rectToQuad.x >= 0.0f) {
				quadCrossRect[i][j] = true;
			}
			else {
				quadCrossRect[i][j] = false;
				rectIn[j] = false;
			}
		}
	}

	int noneFound = found == 0;

	for (int j = 0; j < 4; j++) {
		if (rectIn[j]) {
			addRequest(requests, REQUEST_POINT_PLANE, bPlane, bOther, j, planeID, otherPlaneID);

			found++;
		}
	}

	if (noneFound && found == 4) {
		return found;
	}

	for (int i = 0; i < 4; i++) {
		for (int j = 3; j >= 0; j--) {

			if (rectCrossQuad[i][j] != rectCrossQuad[i][(j + 3) % 4]) {

				if (quadCrossRect[j][i] != quadCrossRect[j][(i + 1) % 4]) {

					addRequest(
						requests,
						REQUEST_EDGE_EDGE_PLANE,
						bOther,
						bPlane,
						block(bOther)->faceVertexToEdge(otherPlaneID, (j + 3) % 4),
						block(bPlane)->faceVertexToEdge(planeID, i),
						0
					);

					found++;
				}
			}
		}
	}

	return found;
}

int BlockBlockContact::computePlaneContact(GeoPairRequests& requests)
{
	if (feature[0] >= 0) {
		planeID = (NormalId) feature[0];
		bPlane = 0;
		bOther = 1;
	}
	else {
		planeID = (NormalId) feature[1];
		bPlane = 1;
		bOther = 0;
	}

	const CoordinateFrame& otherCoord = getBody(bOther)->getCoordinateFrame();
	const CoordinateFrame& planeCoord = getBody(bPlane)->getCoordinateFrame();

	CoordinateFrame otherToPlane = planeCoord.inverse() * otherCoord;

	Block& otherBlock = *block(bOther);
	Block& planeBlock = *block(bPlane);

	int planeFlip = planeID / 3;
	int planeAxis = planeID - 3 * planeFlip;

	otherPlaneID = Math::getClosestObjectNormalId(
		-(Vector3(
			  planeCoord.rotation[0][planeAxis], planeCoord.rotation[1][planeAxis], planeCoord.rotation[2][planeAxis]
		  ) *
		  (float) (1 - 2 * planeFlip)),
		otherCoord.rotation
	);

	Vector2 planeRect = planeBlock.getProjectedVertex(*planeBlock.getFaceVertex(planeID, 0), planeID);

	Vector2 otherQuad[4];

	for (int i = 0; i < 4; i++) {
		const Vector3& otherVertex = *otherBlock.getFaceVertex(otherPlaneID, i);

		Vector3 otherVertexPlaneCoords = otherToPlane.pointToWorldSpace(otherVertex);

		otherQuad[i] = otherBlock.getProjectedVertex(otherVertexPlaneCoords, planeID);
	}

	return intersectRectQuad(requests, planeRect, otherQuad);
}

void BlockBlockContact::addRequest(
	GeoPairRequests& requests, GeoPairRequestType type, int body0, int body1, int id0, int id1, int id2
)
{
	GeoPairRequest& request = requests.requests[requests.count++];

	request.type = (unsigned char) type;
	request.body0 = (unsigned char) body0;
	request.body1 = (unsigned char) body1;
	request.id0 = (unsigned char) id0;
	request.id1 = (unsigned char) id1;
	request.id2 = (unsigned char) id2;
}

bool BlockBlockContact::computeContact(GeoPairRequests& requests)
{
	bool planeContact;

	if (Primitive::aaBoxCollide(*getPrimitive(0), *getPrimitive(1)) && getBestPlaneEdge(planeContact, 0.0f)) {

		if (inKernel()) {
			requests.count = 0;

			if (planeContact) {
				computePlaneContact(requests);
			}
			else {
				addRequest(requests, REQUEST_EDGE_EDGE, 0, 1, feature[0] - 6, feature[1] - 6, 0);
			}
		}

		return true;
	}

	return false;
}

void BlockBlockContact::applyContact(bool touching, const GeoPairRequests& requests)
{
	if (touching) {

		if (inKernel()) {

			matched.resize(0);
			matched.resize(connectors.size());

			for (int i = 0; i < requests.count; i++) {
				Body* b0;
				Body* b1;
				GeoPairType pairType;
				int param0;
				int param1;

				getRequestMatch(requests.requests[i], b0, b1, pairType, param0, param1);

				loadGeoPair(requests.requests[i], matchContactConnector(b0, b1, pairType, param0, param1));
			}

			deleteUnmatchedConnectors();
		}

		return;
	}

	deleteAllConnectors();

	feature[0] = -1;
	feature[1] = -1;
}

bool BlockBlockContact::tryApplyContact(bool touching, const GeoPairRequests& requests, int& matches)
{
	if (!touching) {
		if (!connectors.empty() || !matched.empty()) {
			return false;
		}

		feature[0] = -1;
		feature[1] = -1;

		return true;
	}

	if (!inKernel()) {
		return true;
	}

	if ((int) connectors.size() != requests.count) {
		return false;
	}

	ContactConnector* requestConnectors[GeoPairRequests::capacity];

	matched.resize(0);
	matched.resize(connectors.size());

	for (int i = 0; i < requests.count; i++) {
		Body* b0;
		Body* b1;
		GeoPairType pairType;
		int param0;
		int param1;

		getRequestMatch(requests.requests[i], b0, b1, pairType, param0, param1);

		requestConnectors[i] = nullptr;

		for (unsigned int j = 0; j < matched.size(); j++) {
			if (!matched[j] && connectors[j]->match(b0, b1, pairType, param0, param1)) {
				matched[j] = true;
				requestConnectors[i] = connectors[j];
				break;
			}
		}

		if (requestConnectors[i] == nullptr) {
			return false;
		}
	}

	for (int i = 0; i < requests.count; i++) {
		loadGeoPair(requests.requests[i], requestConnectors[i]);
	}

	matches += requests.count;

	return true;
}

} // namespace RBX
