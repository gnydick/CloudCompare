// ##########################################################################
// #                                                                        #
// #                              CLOUDCOMPARE                              #
// #                                                                        #
// #  This program is free software; you can redistribute it and/or modify  #
// #  it under the terms of the GNU General Public License as published by  #
// #  the Free Software Foundation; version 2 or later of the License.      #
// #                                                                        #
// #  This program is distributed in the hope that it will be useful,       #
// #  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
// #  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          #
// #  GNU General Public License for more details.                          #
// #                                                                        #
// #          COPYRIGHT: EDF R&D / TELECOM ParisTech (ENST-TSI)             #
// #                                                                        #
// ##########################################################################

#include "../include/ccSubMesh.h"

// Local
#include "../include/ccGenericPointCloud.h"
#include "../include/ccMaterialSet.h"
#include "../include/ccMesh.h"

// CCCoreLib
#include <ManualSegmentationTools.h>

// Qt
#include <QString>

// System
#include <cassert>
#include <vector>

ccSubMesh::ccSubMesh(ccMesh& parentMesh)
    : ccGenericMesh("Sub-mesh")
    , m_globalIterator(0)
    , m_associatedMesh(*this, parentMesh)
{
	m_subMeshStamp.touch();

	showColors(parentMesh.colorsShown());
	showNormals(parentMesh.normalsShown());
	showSF(parentMesh.sfShown());
}

void ccSubMesh::setAssociatedMesh(ccMesh& mesh, bool unlinkPreviousOne /*=true*/)
{
	if (m_associatedMesh == &mesh)
		return;

	m_associatedMesh.moveTo(mesh, unlinkPreviousOne);

	m_subMeshStamp.touch();
}

ccSubMesh::MeshLink::MeshLink(ccSubMesh& subMesh, ccMesh& mesh)
    : m_subMesh(subMesh)
    , m_mesh(&mesh)
{
	attach();
}

ccSubMesh::MeshLink::~MeshLink()
{
	m_mesh->subMeshes().remove(&m_subMesh);
}

void ccSubMesh::MeshLink::moveTo(ccMesh& mesh, bool unlinkPreviousOne)
{
	m_mesh->subMeshes().remove(&m_subMesh);
	if (unlinkPreviousOne)
		m_mesh->removeDependencyWith(&m_subMesh);

	m_mesh = &mesh;
	attach();
}

void ccSubMesh::MeshLink::attach()
{
	m_mesh->subMeshes().add(&m_subMesh);
	m_mesh->addDependency(&m_subMesh, DP_NOTIFY_OTHER_ON_UPDATE); // the mesh tells its sub-mesh of its updates
}

std::vector<ccSubMesh*> ccSubMesh::DeletedWithFromOutside(const ccHObject& object)
{
	std::vector<ccSubMesh*> outside;

	// the meshes of the sub-tree that are deleted with the object
	std::vector<const ccHObject*> toVisit{&object};
	while (!toVisit.empty())
	{
		const ccHObject* current = toVisit.back();
		toVisit.pop_back();

		if (const ccMesh* mesh = dynamic_cast<const ccMesh*>(current))
		{
			for (ccSubMesh* subMesh : mesh->subMeshes().all())
			{
				if (subMesh != &object && !object.isAncestorOf(subMesh))
				{
					outside.push_back(subMesh);
				}
			}
		}

		for (unsigned i = 0; i < current->getChildrenNumber(); ++i)
		{
			// a child that its parent does not delete stays
			const ccHObject* child = current->getChild(i);
			if ((current->getDependencyFlagsWith(child) & DP_DELETE_OTHER) == DP_DELETE_OTHER)
			{
				toVisit.push_back(child);
			}
		}
	}

	return outside;
}

//! The stand-in mesh of ccSubMeshLoadParent: an empty mesh with no vertices
class ccSubMeshLoadParent::StandIn : public ccMesh
{
  public:
	StandIn()
	    : ccMesh(nullptr)
	{
		setName("Sub-mesh parent (file being read)");
	}

	//! The sub-meshes that are linked to this mesh
	std::vector<ccSubMesh*> linked() const
	{
		return subMeshes().all();
	}
};

ccSubMeshLoadParent::ccSubMeshLoadParent()
    : m_standIn(std::make_unique<StandIn>())
{
}

ccSubMeshLoadParent::~ccSubMeshLoadParent()
{
	ccHObject*     noRoot    = nullptr;
	const unsigned discarded = discardUnlinked(noRoot);
	if (discarded != 0)
	{
		// the reader ended before it gave them a mesh (a read error), or it did not call discardUnlinked
		ccLog::Warning(QString("[ccSubMeshLoadParent] %1 sub-mesh(es) with no mesh were removed at the end of the load").arg(discarded));
	}
}

ccSubMesh* ccSubMeshLoadParent::newSubMesh()
{
	return new ccSubMesh(*m_standIn);
}

bool ccSubMeshLoadParent::holds(const ccSubMesh& subMesh) const
{
	return subMesh.getAssociatedMesh() == m_standIn.get();
}

unsigned ccSubMeshLoadParent::discardUnlinked(ccHObject*& root)
{
	unsigned discarded = 0;
	while (true)
	{
		// read again at each turn: a deleted sub-mesh takes its children with it
		const std::vector<ccSubMesh*> linked = m_standIn->linked();
		if (linked.empty())
		{
			break;
		}

		// the one that no other one holds in its sub-tree (so that no pointer of 'linked' is used after its deletion)
		ccSubMesh* subMesh = linked.front();
		for (bool moved = true; moved;)
		{
			moved = false;
			for (ccSubMesh* other : linked)
			{
				if (other != subMesh && other->isAncestorOf(subMesh))
				{
					subMesh = other;
					moved   = true;
					break;
				}
			}
		}

		ccHObject* parent = subMesh->getParent();
		if (parent)
		{
			// detach it from its parent first (and remove the dependency link, so that the parent does not delete it)
			parent->removeDependencyWith(subMesh);
			parent->removeChild(subMesh);
		}
		if (root == subMesh)
		{
			root = nullptr;
		}
		delete subMesh;
		++discarded;
	}
	return discarded;
}

void ccSubMesh::notifyMeshDataChanged()
{
	m_subMeshStamp.touch();
}

ccMeshVertexCache* ccSubMesh::vertexCacheForDraw()
{
	return m_associatedMesh->vertexCacheForDraw();
}

void ccSubMesh::onUpdateOf(ccHObject* obj)
{
	if (obj == m_associatedMesh)
		m_bBox.setValidity(false);
}

ccGenericPointCloud* ccSubMesh::getAssociatedCloud() const
{
	return m_associatedMesh->getAssociatedCloud();
}

CCCoreLib::GenericTriangle* ccSubMesh::_getNextTriangle() // temporary object
{
	return m_globalIterator < size() ? m_associatedMesh->_getTriangle(m_triIndexes[m_globalIterator++]) : nullptr;
}

CCCoreLib::VerticesIndexes* ccSubMesh::getNextTriangleVertIndexes()
{
	return m_globalIterator < size() ? m_associatedMesh->getTriangleVertIndexes(m_triIndexes[m_globalIterator++]) : nullptr;
}

bool ccSubMesh::interpolateNormals(unsigned triIndex, const CCVector3& P, CCVector3& N)
{
	if (triIndex < size())
		return m_associatedMesh->interpolateNormals(getTriGlobalIndex(triIndex), P, N);

	// shouldn't happen
	assert(false);
	return false;
}

bool ccSubMesh::interpolateNormalsBC(unsigned triIndex, const CCVector3d& w, CCVector3& N)
{
	if (triIndex < size())
		return m_associatedMesh->interpolateNormalsBC(getTriGlobalIndex(triIndex), w, N);

	// shouldn't happen
	assert(false);
	return false;
}

bool ccSubMesh::interpolateColors(unsigned triIndex, const CCVector3& P, ccColor::Rgb& color)
{
	if (triIndex < size())
		return m_associatedMesh->interpolateColors(getTriGlobalIndex(triIndex), P, color);

	// shouldn't happen
	assert(false);
	return false;
}

bool ccSubMesh::interpolateColorsBC(unsigned triIndex, const CCVector3d& w, ccColor::Rgb& color)
{
	if (triIndex < size())
		return m_associatedMesh->interpolateColorsBC(getTriGlobalIndex(triIndex), w, color);

	// shouldn't happen
	assert(false);
	return false;
}

bool ccSubMesh::interpolateColors(unsigned triIndex, const CCVector3& P, ccColor::Rgba& color)
{
	if (triIndex < size())
		return m_associatedMesh->interpolateColors(getTriGlobalIndex(triIndex), P, color);

	// shouldn't happen
	assert(false);
	return false;
}

bool ccSubMesh::interpolateColorsBC(unsigned triIndex, const CCVector3d& w, ccColor::Rgba& color)
{
	if (triIndex < size())
		return m_associatedMesh->interpolateColorsBC(getTriGlobalIndex(triIndex), w, color);

	// shouldn't happen
	assert(false);
	return false;
}

bool ccSubMesh::getColorFromMaterial(unsigned triIndex, const CCVector3& P, ccColor::Rgba& color, bool interpolateColorIfNoTexture)
{
	if (triIndex < size())
		return m_associatedMesh->getColorFromMaterial(getTriGlobalIndex(triIndex), P, color, interpolateColorIfNoTexture);

	// shouldn't happen
	assert(false);
	return false;
}

bool ccSubMesh::getVertexColorFromMaterial(unsigned triIndex, unsigned char vertIndex, ccColor::Rgba& color, bool returnColorIfNoTexture)
{
	if (triIndex < size())
		return m_associatedMesh->getVertexColorFromMaterial(getTriGlobalIndex(triIndex), vertIndex, color, returnColorIfNoTexture);

	// shouldn't happen
	assert(false);
	return false;
}

CCCoreLib::GenericTriangle* ccSubMesh::_getTriangle(unsigned triIndex) // temporary object
{
	if (triIndex < size())
		return m_associatedMesh->_getTriangle(getTriGlobalIndex(triIndex));

	// shouldn't happen
	assert(false);
	return nullptr;
}

void ccSubMesh::getTriangleVertices(unsigned triangleIndex, CCVector3& A, CCVector3& B, CCVector3& C) const
{
	if (triangleIndex < size())
	{
		m_associatedMesh->getTriangleVertices(getTriGlobalIndex(triangleIndex), A, B, C);
	}
	else
	{
		// shouldn't happen
		assert(false);
	}
}

CCCoreLib::VerticesIndexes* ccSubMesh::getTriangleVertIndexes(unsigned triangleIndex)
{
	if (triangleIndex < size())
		return m_associatedMesh->getTriangleVertIndexes(getTriGlobalIndex(triangleIndex));

	// shouldn't happen
	assert(false);
	return nullptr;
}

ccSubMesh* ccSubMesh::createNewSubMeshFromSelection(bool removeSelectedTriangles, IndexMap* newRemainingTriangleIndexes /*=nullptr*/)
{
	ccGenericPointCloud* vertices = getAssociatedCloud();
	if (!vertices)
	{
		assert(false);
		return nullptr;
	}

	const ccGenericPointCloud::VisibilityTableType& verticesVisibility = std::as_const(*vertices).getTheVisibilityArray(); // const: a read must not touch the stamp
	if (verticesVisibility.size() < vertices->size())
	{
		ccLog::Warning(QString("[Sub-mesh %1] Internal error: vertex visibility table not instantiated!").arg(getName()));
		return nullptr;
	}

	std::vector<int> selectedTriangleIndexes;

	size_t triNum = m_triIndexes.size();
	try
	{
		selectedTriangleIndexes.reserve(triNum);
	}
	catch (const std::bad_alloc&)
	{
		ccLog::Warning(QString("[Sub-mesh %1] Not enough memory").arg(getName()));
		return nullptr;
	}

	int validIndex = 0;
	for (unsigned globalIndex : m_triIndexes)
	{
		const CCCoreLib::VerticesIndexes* tsi = m_associatedMesh->getTriangleVertIndexes(globalIndex);
		// triangle is visible?
		if (verticesVisibility[tsi->i1] == CCCoreLib::POINT_VISIBLE
		    && verticesVisibility[tsi->i2] == CCCoreLib::POINT_VISIBLE
		    && verticesVisibility[tsi->i3] == CCCoreLib::POINT_VISIBLE)
		{
			selectedTriangleIndexes.push_back(++validIndex);
		}
		else
		{
			selectedTriangleIndexes.push_back(-1);
		}
	}

	return createNewSubMeshFromSelection(removeSelectedTriangles, selectedTriangleIndexes, newRemainingTriangleIndexes);
}

ccSubMesh* ccSubMesh::createNewSubMeshFromSelection(bool                    removeSelectedTriangles,
                                                    const std::vector<int>& selectedTriangleIndexes,
                                                    IndexMap*               newRemainingTriangleIndexes /*=nullptr*/)
{
	if (selectedTriangleIndexes.size() < m_associatedMesh->size())
	{
		ccLog::Error(QString("[Sub-mesh %1] Internal error: input triangle indexes vector size is invalid").arg(getName()));
		return nullptr;
	}

	// we count the number of selected triangles
	size_t selectedTriangleCount = 0;
	{
		for (unsigned globalIndex : m_triIndexes)
		{
			// triangle is selected?
			if (selectedTriangleIndexes[globalIndex] >= 0)
			{
				++selectedTriangleCount;
			}
		}
	}

	// nothing to do
	if (selectedTriangleCount == 0)
	{
		if (newRemainingTriangleIndexes) // we still have to translate global indexes!
		{
			for (unsigned& globalIndex : m_triIndexes)
			{
				globalIndex = newRemainingTriangleIndexes->at(globalIndex);
			}
			m_subMeshStamp.touch();
		}
		return nullptr;
	}

	ccSubMesh* newSubMesh = new ccSubMesh(*m_associatedMesh);
	if (!newSubMesh->reserve(size()))
	{
		ccLog::Error("[ccSubMesh::createNewSubMeshFromSelection] Not enough memory!");
		return nullptr;
	}

	// create sub-mesh
	{
		size_t triCount = m_triIndexes.size();

		unsigned lastTriIndex = 0;
		for (size_t i = 0; i < triCount; ++i)
		{
			unsigned                          globalIndex = m_triIndexes[i];
			const CCCoreLib::VerticesIndexes* tsi         = m_associatedMesh->getTriangleVertIndexes(globalIndex);

			// triangle is selected?
			if (selectedTriangleIndexes[globalIndex] >= 0)
			{
				newSubMesh->addTriangleIndex(static_cast<unsigned>(selectedTriangleIndexes[globalIndex]));
			}
			else if (removeSelectedTriangles) // triangle is not selected? It stays in the original mesh!
			{
				// we replace the 'last' valid triangle by this one
				assert(lastTriIndex <= i);
				m_triIndexes[lastTriIndex++] = newRemainingTriangleIndexes ? newRemainingTriangleIndexes->at(globalIndex) : globalIndex;
			}
		}

		// resize original mesh
		if (removeSelectedTriangles && lastTriIndex < triCount)
		{
			resize(lastTriIndex); // can't fail, always smaller
			m_bBox.setValidity(false);
			notifyGeometryUpdate();
		}
		if (removeSelectedTriangles)
		{
			m_subMeshStamp.touch();
		}
	}

	if (newSubMesh->size() != 0)
	{
		newSubMesh->setName(getName() + QString(".part"));
		newSubMesh->resize(newSubMesh->size());
		newSubMesh->setDisplay(getDisplay());
		newSubMesh->showColors(colorsShown());
		newSubMesh->showNormals(normalsShown());
		newSubMesh->showMaterials(materialsShown());
		newSubMesh->showSF(sfShown());
		newSubMesh->enableStippling(stipplingEnabled());
		newSubMesh->showWired(isShownAsWire());
	}
	else
	{
		assert(false);
		delete newSubMesh;
		newSubMesh = nullptr;
	}

	return newSubMesh;
}

bool ccSubMesh::normalsShown() const
{
	return (ccHObject::normalsShown() || triNormsShown());
}

#define CC_SUB_MESH_TRANSIENT_CONST_TEST(method) \
	bool ccSubMesh::method() const \
	{ \
		return m_associatedMesh->method(); \
	}

CC_SUB_MESH_TRANSIENT_CONST_TEST(hasColors);
CC_SUB_MESH_TRANSIENT_CONST_TEST(hasNormals);
CC_SUB_MESH_TRANSIENT_CONST_TEST(hasScalarFields);
CC_SUB_MESH_TRANSIENT_CONST_TEST(hasDisplayedScalarField);
CC_SUB_MESH_TRANSIENT_CONST_TEST(hasMaterials);
CC_SUB_MESH_TRANSIENT_CONST_TEST(hasTextures);
CC_SUB_MESH_TRANSIENT_CONST_TEST(hasTriNormals);

bool ccSubMesh::hasUniqueMaterial()
{
	// Despite overriding ccMesh, a submesh doesn't know how materials and per-triangle material indexes are modified.
	// Thus we cannot trust the local m_hasUniqueMaterial optional, and we can only rely on the parent mesh's version.
	return m_associatedMesh->hasUniqueMaterial();
}

ccMaterialSet::Shared ccSubMesh::getMaterialSet() const
{
	return m_associatedMesh->getMaterialSet();
}

int ccSubMesh::getTriangleMtlIndex(unsigned triangleIndex) const
{
	return m_associatedMesh->getTriangleMtlIndex(getTriGlobalIndex(triangleIndex));
}

TextureCoordsContainer::Shared ccSubMesh::getTexCoordinatesTable() const
{
	return m_associatedMesh->getTexCoordinatesTable();
}

void ccSubMesh::getTriangleTexCoordinates(unsigned triIndex, const TexCoords2D*& tx1, const TexCoords2D*& tx2, const TexCoords2D*& tx3) const
{
	assert(triIndex < size());
	m_associatedMesh->getTriangleTexCoordinates(getTriGlobalIndex(triIndex), tx1, tx2, tx3);
}

bool ccSubMesh::hasPerTriangleTexCoordIndexes() const
{
	return m_associatedMesh->hasPerTriangleTexCoordIndexes();
}

void ccSubMesh::getTriangleTexCoordinatesIndexes(unsigned triangleIndex, int& i1, int& i2, int& i3) const
{
	assert(triangleIndex < size());
	m_associatedMesh->getTriangleTexCoordinatesIndexes(getTriGlobalIndex(triangleIndex), i1, i2, i3);
}

void ccSubMesh::getTriangleNormalIndexes(unsigned triangleIndex, int& i1, int& i2, int& i3) const
{
	assert(triangleIndex < size());
	m_associatedMesh->getTriangleNormalIndexes(getTriGlobalIndex(triangleIndex), i1, i2, i3);
}

void ccSubMesh::getTriangleCompressedNormals(unsigned triangleIndex, CompressedNormType& Na, CompressedNormType& Nb, CompressedNormType& Nc) const
{
	assert(triangleIndex < size());
	m_associatedMesh->getTriangleCompressedNormals(getTriGlobalIndex(triangleIndex), Na, Nb, Nc);
}

void ccSubMesh::getTriangleNormals(unsigned triangleIndex, const CCVector3*& Na, const CCVector3*& Nb, const CCVector3*& Nc) const
{
	assert(triangleIndex < size());
	m_associatedMesh->getTriangleNormals(getTriGlobalIndex(triangleIndex), Na, Nb, Nc);
}

NormsIndexesTableType::Shared ccSubMesh::getTriNormsTable() const
{
	return m_associatedMesh->getTriNormsTable();
}

void ccSubMesh::clear(bool releaseMemory)
{
	if (releaseMemory)
		m_triIndexes.resize(0);
	else
		m_triIndexes.clear();
	m_bBox.setValidity(false);
	m_subMeshStamp.touch();
}

bool ccSubMesh::addTriangleIndex(unsigned globalIndex)
{
	try
	{
		m_triIndexes.emplace_back(globalIndex);
	}
	catch (const std::bad_alloc&)
	{
		// not enough memory
		return false;
	}

	m_bBox.setValidity(false);
	m_subMeshStamp.touch();

	return true;
}

bool ccSubMesh::addTriangleIndex(unsigned firstIndex, unsigned lastIndex)
{
	if (firstIndex >= lastIndex)
	{
		assert(false);
		return false;
	}

	unsigned range = lastIndex - firstIndex; // lastIndex is excluded

	try
	{
		m_triIndexes.reserve(m_triIndexes.size() + range);
	}
	catch (const std::bad_alloc&)
	{
		// not enough memory
		return false;
	}

	for (unsigned i = firstIndex; i < lastIndex; ++i)
	{
		m_triIndexes.emplace_back(i);
	}

	m_bBox.setValidity(false);
	m_subMeshStamp.touch();

	return true;
}

void ccSubMesh::setTriangleIndex(unsigned localIndex, unsigned globalIndex)
{
	assert(localIndex < size());
	m_triIndexes[localIndex] = globalIndex;
	m_bBox.setValidity(false);
	m_subMeshStamp.touch();
}

bool ccSubMesh::reserve(size_t n)
{
	try
	{
		m_triIndexes.reserve(n);
	}
	catch (const std::bad_alloc&)
	{
		// not enough memory
		return false;
	}
	return true;
}

bool ccSubMesh::resize(size_t n)
{
	try
	{
		m_triIndexes.resize(n);
	}
	catch (const std::bad_alloc&)
	{
		// not enough memory
		return false;
	}
	m_subMeshStamp.touch();
	return true;
}

unsigned ccSubMesh::capacity() const
{
	return static_cast<unsigned>(m_triIndexes.capacity());
}

void ccSubMesh::refreshBB()
{
	m_bBox.clear();

	for (unsigned globalIndex : m_triIndexes)
	{
		CCCoreLib::GenericTriangle* tri = m_associatedMesh->_getTriangle(globalIndex);
		m_bBox.add(*tri->_getA());
		m_bBox.add(*tri->_getB());
		m_bBox.add(*tri->_getC());
	}

	notifyGeometryUpdate();
}

ccBBox ccSubMesh::getOwnBB(bool withGLFeatures /*=false*/)
{
	// force BB refresh if necessary
	if (!m_bBox.isValid() && size() != 0)
	{
		refreshBB();
	}

	return m_bBox;
}

void ccSubMesh::getBoundingBox(CCVector3& bbMin, CCVector3& bbMax)
{
	// force BB refresh if necessary
	if (!m_bBox.isValid() && size() != 0)
	{
		refreshBB();
	}

	bbMin = m_bBox.minCorner();
	bbMax = m_bBox.maxCorner();
}

bool ccSubMesh::toFile_MeOnly(QFile& out, short dataVersion) const
{
	assert(out.isOpen() && (out.openMode() & QIODevice::WriteOnly));
	if (dataVersion < 29)
	{
		assert(false);
		return false;
	}

	if (!ccGenericMesh::toFile_MeOnly(out, dataVersion))
	{
		return false;
	}

	// we can't save the associated mesh here (as it may already be saved)
	// so instead we save it's unique ID (dataVersion>=29)
	// WARNING: the mesh must be saved in the same BIN file! (responsibility of the caller)
	uint32_t meshUniqueID = static_cast<uint32_t>(m_associatedMesh->getUniqueID());
	if (out.write((const char*)&meshUniqueID, 4) < 0)
		return WriteError();

	// references (dataVersion>=29)
	if (!ccSerializationHelper::GenericArrayToFile<unsigned, 1, unsigned>(m_triIndexes, out))
		return WriteError();

	return true;
}

bool ccSubMesh::fromFile_MeOnly(QFile& in, LoadingContext& context)
{
	if (!ccGenericMesh::fromFile_MeOnly(in, context))
		return false;

	// as the associated mesh can't be saved directly
	// we only store its unique ID (dataVersion>=29) --> we hope we will find it at loading time (i.e. this
	// is the responsibility of the caller to make sure that all dependencies are saved together)
	uint32_t meshUniqueID = 0;
	if (in.read((char*)&meshUniqueID, 4) < 0)
		return ReadError();
	context.incompleteEntities.insert(this, {LoadingContext::Dependency{meshUniqueID, LoadingContext::Dependency::SUBMESH_ASSOCIATED_MESH}});

	// references (dataVersion>=29)
	if (!ccSerializationHelper::GenericArrayFromFile<unsigned, 1, unsigned>(m_triIndexes, in, context.dataVersion, "triangle indexes"))
		return ReadError();

	m_subMeshStamp.touch();
	return true;
}

short ccSubMesh::minimumFileVersion_MeOnly() const
{
	short minVersion = std::max(static_cast<short>(29), ccSerializationHelper::GenericArrayToFileMinVersion());
	return std::max(minVersion, ccGenericMesh::minimumFileVersion_MeOnly());
}
