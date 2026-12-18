#include "View.h"

#include "BrickMesh.h"
#include "CylinderMesh.h"
#include "HeadMesh.h"
#include "MaterialFactory.h"
#include "PBBMesh.h"
#include "Part.h"
#include "SphereMesh.h"
#include "TorsoMesh.h"
#include "WedgeMesh.h"
#include "appdraw/RbxSceneManager.h"
#include "appdraw/RbxSky.h"
#include "appdraw/VisualEngine.h"
#include "renderlib/G3DTextureManager.h"
#include "renderlibnew/AggregatingSceneManager.h"
#include "util/ContentProvider.h"
#include "util/standardout.h"
#include "v8datamodel/DataModel.h"
#include "v8datamodel/Decal.h"
#include "v8datamodel/Lighting.h"
#include "v8datamodel/PartInstance.h"
#include "v8datamodel/Sky.h"
#include "v8datamodel/Workspace.h"

#include <G3D/GImage.h>
#include <OgreDataStream.h>
#include <OgreException.h>
#include <OgreImage.h>
#include <OgreLogManager.h>
#include <OgreMaterialManager.h>
#include <OgrePass.h>
#include <OgreResourceGroupManager.h>
#include <OgreStringConverter.h>
#include <OgreTechnique.h>
#include <OgreTextureManager.h>
#include <OgreTextureUnitState.h>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace RBX::ViewNew {

const char* imageFormatSuffixes[] = {"JPG", "BMP", "TGA", "PCX", "ICO", "PNG", "PPM", "PPM"};

static std::string skyTextureName(const std::string& file)
{
	std::string baseName;
	std::string path;
	Ogre::StringUtil::splitFilename(file, baseName, path);
	if (baseName.find('.') != std::string::npos) {
		return file;
	}

	G3D::GImage::Format format = G3D::GImage::resolveFormat(file);
	if (format >= 0 && format < static_cast<int>(std::size(imageFormatSuffixes))) {
		return file + "." + imageFormatSuffixes[format];
	}
	return file + ".raw";
}

static bool loadSkyTexture(const std::string& file, const std::string& name)
{
	Ogre::TextureManager& textureManager = Ogre::TextureManager::getSingleton();
	if (name == file || textureManager.resourceExists(name)) {
		return true;
	}

	try {
		std::ifstream stream(file, std::ios_base::in | std::ios_base::binary);
		std::string data((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
		Ogre::DataStreamPtr dataStream(new Ogre::MemoryDataStream(data.data(), data.size()));
		Ogre::Image image;
		image.load(dataStream, name.substr(name.find_last_of('.') + 1));
		textureManager.loadImage(name, Ogre::ResourceGroupManager::DEFAULT_RESOURCE_GROUP_NAME, image);
		return true;
	}
	catch (Ogre::Exception& e) {
		Ogre::LogManager::getSingleton().logMessage(std::string("RBX error in skybox: ") + e.what());
		return false;
	}
}

void View::invalidateLighting(bool updateSkybox)
{
	lightingValid = false;
	if (updateSkybox) {
		m_skyBoxValid = false;
	}
}

bool bevelsEnabled = true;

void setBevelsEnabled(bool value)
{
	bevelsEnabled = value;
	brickMeshBevels = value;
}

bool getBevelsEnabled()
{
	return bevelsEnabled;
}

Instance* View::getWorkspace()
{
	return dataModel->getWorkspace();
}

float View::getShadingQuality() const
{
	return renderLibScene->getShadingQuality();
}

float View::getMeshDetail() const
{
	return renderLibScene->getMeshDetail();
}

void View::updateSettings(float shadingQuality, float meshDetail, bool shadows, float cameraDistance)
{
	renderLibScene->setThrottle(shadingQuality, meshDetail, shadows, cameraDistance);
}

RenderStats& View::getRenderStats()
{
	return renderLibScene->renderStats;
}

void View::onWorkspaceDescendentAdded(std::shared_ptr<Instance> descendent)
{
	PartInstance* part = dynamic_cast<PartInstance*>(descendent.get());
	if (part) {
		new Part(shared_from(part), this);
	}
	else if (PartInstance* parentPart = dynamic_cast<PartInstance*>(descendent->getParent())) {
		RBX::Texture* texture = dynamic_cast<RBX::Texture*>(descendent.get());
		if (texture) {
			new Texture(*texture, *parentPart, this);
			return;
		}

		RBX::Decal* decal = dynamic_cast<RBX::Decal*>(descendent.get());
		if (decal) {
			new Decal(*decal, *parentPart, this);
			return;
		}
	}
}

void View::suppressSkybox()
{
	Lighting* lighting = dataModel ? dataModel->create<Lighting>() : nullptr;

	renderLibScene->presetLighting(
		nullptr, lighting->getSkyParameters(), lighting->getAmbientTop(), lighting->getAmbientBottom()
	);

	G3D::Color4 clearColor = lighting->getClearColor();
	renderLibScene->colorClearValue = clearColor;
}

void View::loadSkyBox(void* rd)
{
	Ogre::VisualEngine* engine = static_cast<Ogre::VisualEngine*>(rd);
	std::string files[6];
	Lighting* lighting = dataModel ? dataModel->create<Lighting>() : nullptr;

	ContentId up = ContentId();
	ContentId lf = ContentId();
	ContentId rt = ContentId();
	ContentId bk = ContentId();
	ContentId ft = ContentId();
	ContentId dn = ContentId();
	if (lighting->sky == nullptr) {
		up = ContentId::fromAssets("Sky\\null_plainsky512_up.jpg");
		lf = ContentId::fromAssets("Sky\\null_plainsky512_lf.jpg");
		rt = ContentId::fromAssets("Sky\\null_plainsky512_rt.jpg");
		bk = ContentId::fromAssets("Sky\\null_plainsky512_bk.jpg");
		ft = ContentId::fromAssets("Sky\\null_plainsky512_ft.jpg");
		dn = ContentId::fromAssets("Sky\\null_plainsky512_dn.jpg");
	}
	else {
		up = lighting->sky->skyUp;
		dn = lighting->sky->skyDn;
		lf = lighting->sky->skyLf;
		rt = lighting->sky->skyRt;
		ft = lighting->sky->skyFt;
		bk = lighting->sky->skyBk;
	}

	std::string skyFolder =
		ContentProvider::singleton().getAssetFile("Sky") + (char) std::filesystem::path::preferred_separator;
	try {
		files[0] = ContentProvider::singleton().getFile(ft);
		files[1] = ContentProvider::singleton().getFile(bk);
		files[2] = ContentProvider::singleton().getFile(lf);
		files[3] = ContentProvider::singleton().getFile(rt);
		files[4] = ContentProvider::singleton().getFile(up);
		files[5] = ContentProvider::singleton().getFile(dn);
	}
	catch (...) {
		files[0] = skyFolder + "null_plainsky512_ft.jpg";
		files[1] = skyFolder + "null_plainsky512_bk.jpg";
		files[2] = skyFolder + "null_plainsky512_lf.jpg";
		files[3] = skyFolder + "null_plainsky512_rt.jpg";
		files[4] = skyFolder + "null_plainsky512_up.jpg";
		files[5] = skyFolder + "null_plainsky512_dn.jpg";
	}

	static const char* faceNames[6] = {"ft", "bk", "lf", "rt", "up", "dn"};
	std::string names[6];
	for (int i = 0; i < 6; i++) {
		names[i] = skyTextureName(files[i]);
	}

	if (Ogre::MaterialManager::getSingleton().resourceExists("rbxskybox")) {
		Ogre::MaterialManager::getSingleton().remove("rbxskybox");
	}
	try {
		for (int i = 0; i < 6; i++) {
			if (!loadSkyTexture(files[i], names[i])) {
				names[i] = skyFolder + "null_plainsky512_" + faceNames[i] + ".jpg";
			}
		}

		std::string faces[6] = {names[1], names[0], names[2], names[3], names[4], names[5]};
		Ogre::MaterialPtr material = Ogre::MaterialManager::getSingleton().create(
			"rbxskybox", Ogre::ResourceGroupManager::DEFAULT_RESOURCE_GROUP_NAME
		);
		Ogre::Pass* pass = material->getTechnique(0)->getPass(0);
		pass->setLightingEnabled(false);
		pass->setDepthWriteEnabled(false);
		Ogre::TextureUnitState* textureUnit = pass->createTextureUnitState();
		textureUnit->setCubicTextureName(faces, false);
		textureUnit->setTextureAddressingMode(Ogre::TextureUnitState::TAM_CLAMP);

		Ogre::RbxSceneManager* sceneManager = static_cast<Ogre::RbxSceneManager*>(engine->m_sceneManager);
		sceneManager->m_skyFolder = skyFolder;
		engine->m_sceneManager->setSkyBox(
			true,
			"rbxskybox",
			2700.0f,
			true,
			Ogre::Quaternion::IDENTITY,
			Ogre::ResourceGroupManager::DEFAULT_RESOURCE_GROUP_NAME
		);
	}
	catch (Ogre::Exception& e) {
		Ogre::LogManager::getSingleton().logMessage(std::string("RBX error in skybox: ") + e.what());
	}
}

void View::updateLighting(void* rd)
{
	if (!lightingValid) {
		Ogre::VisualEngine* engine = static_cast<Ogre::VisualEngine*>(rd);
		Lighting* lighting = dataModel ? dataModel->create<Lighting>() : nullptr;

		if (lighting->isSkySuppressed()) {
			engine->m_sceneManager->setSkyBox(
				false,
				"",
				5000.0f,
				true,
				Ogre::Quaternion::IDENTITY,
				Ogre::ResourceGroupManager::DEFAULT_RESOURCE_GROUP_NAME
			);
		}
		else if (!m_skyBoxValid) {
			try {
				loadSkyBox(rd);
				m_skyBoxValid = true;
			}
			catch (G3D::GImage::Error& e) {
				StandardOut::singleton()->print(MESSAGE_ERROR, "Failed to load sky box. %s", e.reason.c_str());
			}
			catch (...) {
				StandardOut::singleton()->print(MESSAGE_ERROR, "Failed to load sky box");
			}
		}

		renderLibScene->presetLighting(
			std::shared_ptr<Render::G3DSky>(),
			lighting->getSkyParameters(),
			lighting->getAmbientTop(),
			lighting->getAmbientBottom()
		);
		G3D::Color4 clearColor = lighting->getClearColor();
		renderLibScene->colorClearValue = clearColor;
		Ogre::RbxSceneManager* sceneManager = static_cast<Ogre::RbxSceneManager*>(engine->m_sceneManager);
		if (!sceneManager->m_sky.isNull()) {
			sceneManager->m_sky->update(engine, lighting->getSkyParameters());
		}
		lightingValid = true;
	}
}

void View::render(void* rd)
{
	updateLighting(rd);
	renderLibScene->render(static_cast<Render::G3DRenderDevice*>(rd), dataModel->getWorkspace()->getGCamera());
}

View::View(std::shared_ptr<DataModel> dataModel, Gpu::Device& device)
	: dataModel(dataModel), lightingValid(false), renderLibScene(new RenderNew::RenderScene()),
	  textureManager(new Render::G3DTextureManager(device)), m_skyBoxValid(false)
{
	sceneManager.reset(new RenderNew::AggregatingSceneManager(renderLibScene.get()));

	materialFactory.reset(new MaterialFactory(textureManager.get()));

	renderLibScene->setThrottle(0, 0, false, 0);

	Lighting* lighting = dataModel ? dataModel->create<Lighting>() : nullptr;
	lightingChangedConnection = Lighting::event_LightingChanged.connect(
		lighting, [this](bool updateSkybox) { invalidateLighting(updateSkybox); }, 10
	);

	dataModel->getWorkspace()->visitDescendents([this](const std::shared_ptr<Instance>& descendent) {
		onWorkspaceDescendentAdded(descendent);
	});
	workspaceDescendentAddedConnection = Instance::event_descendentAdded.connect(
		dataModel->getWorkspace(),
		[this](const std::shared_ptr<Instance>& descendent) { onWorkspaceDescendentAdded(descendent); },
		10
	);
}

View::~View()
{
	sceneManager->clear();

	if (dataModel) {
		dataModel->find<Lighting>();
	}

	MeshFactory<CylinderAlongXMesh, 1>::flushCache();
	MeshFactory<SphereMesh, 1>::flushCache();
	MeshFactory<PBBMesh, 4>::flushCache();
	MeshFactory<HeadMesh, 1>::flushCache();
	MeshFactory<TorsoMesh, 1>::flushCache();
	MeshFactory<WedgeMesh, 1>::flushCache();
	BrickMesh::flushCache();
}

void View::updateLighting()
{
}

} // namespace RBX::ViewNew
