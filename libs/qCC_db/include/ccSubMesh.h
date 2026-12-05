#pragma once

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

// Local
#include "ccBBox.h"
#include "ccChangeStamp.h"
#include "ccGenericMesh.h"

// System
#include <memory>

class ccMesh;

//! A sub-mesh
/** Equivalent to a CCCoreLib::ReferenceCloud for a mesh.
    A sub-mesh always has an associated mesh (#213): the constructor and setAssociatedMesh take a mesh, not a pointer.
    The associated mesh owns the sub-mesh (#219): the mesh deletes its sub-meshes in its destructor, child of the mesh
    or not. So the associated mesh lives as long as the sub-mesh. Not checked: a sub-mesh that is not made with 'new'
    (a local variable) must be destroyed before its mesh.
 **/
class QCC_DB_LIB_API ccSubMesh : public ccGenericMesh
{
  public:
	//! Default constructor
	/** \param parentMesh the associated mesh
	 **/
	explicit ccSubMesh(ccMesh& parentMesh);
	//! Destructor
	~ccSubMesh() override = default;

	//! Returns class ID
	CC_CLASS_ENUM getClassID() const override
	{
		return CC_TYPES::SUB_MESH;
	}

	// inherited methods (ccHObject)
	ccBBox getOwnBB(bool withGLFeatures = false) override;
	bool   isSerializable() const override
	{
		return true;
	}

	// inherited methods (ccGenericMesh)
	ccGenericPointCloud*           getAssociatedCloud() const override;
	void                           refreshBB() override;
	bool                           interpolateNormalsBC(unsigned triIndex, const CCVector3d& w, CCVector3& N) override;
	bool                           interpolateColors(unsigned triIndex, const CCVector3& P, ccColor::Rgb& color) override;
	bool                           interpolateColorsBC(unsigned triIndex, const CCVector3d& w, ccColor::Rgb& color) override;
	bool                           interpolateColors(unsigned triIndex, const CCVector3& P, ccColor::Rgba& color) override;
	bool                           interpolateColorsBC(unsigned triIndex, const CCVector3d& w, ccColor::Rgba& color) override;
	bool                           getColorFromMaterial(unsigned triIndex, const CCVector3& P, ccColor::Rgba& color, bool interpolateColorIfNoTexture) override;
	bool                           getVertexColorFromMaterial(unsigned triIndex, unsigned char vertIndex, ccColor::Rgba& color, bool returnColorIfNoTexture) override;
	bool                           hasMaterials() const override;
	ccMaterialSet::Shared          getMaterialSet() const override;
	int                            getTriangleMtlIndex(unsigned triangleIndex) const override;
	bool                           hasTextures() const override;
	TextureCoordsContainer::Shared getTexCoordinatesTable() const override;
	void                           getTriangleTexCoordinates(unsigned triIndex, const TexCoords2D*& tx1, const TexCoords2D*& tx2, const TexCoords2D*& tx3) const override;
	bool                           hasPerTriangleTexCoordIndexes() const override;
	void                           getTriangleTexCoordinatesIndexes(unsigned triangleIndex, int& i1, int& i2, int& i3) const override;
	bool                           hasTriNormals() const override;
	void                           getTriangleNormalIndexes(unsigned triangleIndex, int& i1, int& i2, int& i3) const override;
	void                           getTriangleCompressedNormals(unsigned triangleIndex, CompressedNormType& Na, CompressedNormType& Nb, CompressedNormType& Nc) const override;
	void                           getTriangleNormals(unsigned triangleIndex, const CCVector3*& Na, const CCVector3*& Nb, const CCVector3*& Nc) const override;
	NormsIndexesTableType::Shared  getTriNormsTable() const override;
	//! Touches the sub-mesh stamp
	void notifyMeshDataChanged() override;
	//! Returns the vertex cache of the associated mesh
	/** A sub-mesh holds index buffers only: it draws from the vertex buffers of its parent.
	 **/
	ccMeshVertexCache* vertexCacheForDraw() override;
	unsigned           capacity() const override;
	void               setGlobalShift(const CCVector3d& shift) override
	{ /* this method shouldn't be called on ccSubMesh instances */
		assert(false);
	}
	void setGlobalScale(double scale) override
	{ /* this method shouldn't be called on ccSubMesh instances */
		assert(false);
	}

	// inherited methods (ccDrawableObject)
	bool hasColors() const override;
	bool hasNormals() const override;
	bool hasScalarFields() const override;
	bool hasDisplayedScalarField() const override;
	bool normalsShown() const override;
	bool hasUniqueMaterial() override;

	// inherited methods (GenericIndexedMesh)
	inline unsigned size() const override
	{
		return static_cast<unsigned>(m_triIndexes.size());
	}
	inline void placeIteratorAtBeginning() override
	{
		m_globalIterator = 0;
	}
	CCCoreLib::GenericTriangle* _getNextTriangle() override;           // temporary object
	CCCoreLib::GenericTriangle* _getTriangle(unsigned index) override; // temporary object
	CCCoreLib::VerticesIndexes* getNextTriangleVertIndexes() override;
	CCCoreLib::VerticesIndexes* getTriangleVertIndexes(unsigned triangleIndex) override;
	void                        getTriangleVertices(unsigned triangleIndex, CCVector3& A, CCVector3& B, CCVector3& C) const override;
	void                        getBoundingBox(CCVector3& bbMin, CCVector3& bbMax) override;
	bool                        interpolateNormals(unsigned triIndex, const CCVector3& P, CCVector3& N) override;

	//! Change stamp of the triangle references and of the associated mesh link (read by GPU buffer caches)
	inline ccChangeStamp& subMeshStamp() const
	{
		return m_subMeshStamp;
	}

	//! Returns global index (i.e. relative to the associated mesh) of a given element
	/** \param localIndex local index (i.e. relative to the internal index container)
	 **/
	inline unsigned getTriGlobalIndex(unsigned localIndex) const
	{
		return m_triIndexes[localIndex];
	}

	//! Returns the global index of the triangle pointed by the current element
	inline unsigned getCurrentTriGlobalIndex() const
	{
		assert(m_globalIterator < size());
		return m_triIndexes[m_globalIterator];
	}

	//! Forwards the local element iterator
	inline void forwardIterator()
	{
		++m_globalIterator;
	}

	//! Clears the mesh
	void clear(bool releaseMemory);

	//! Triangle global index insertion mechanism
	/** \param globalIndex a triangle global index
	    \return false if not enough memory
	**/
	bool addTriangleIndex(unsigned globalIndex);

	//! Triangle global index insertion mechanism (range)
	/** \param firstIndex first triangle global index of range
	    \param lastIndex last triangle global index of range (excluded)
	    \return false if not enough memory
	**/
	bool addTriangleIndex(unsigned firstIndex, unsigned lastIndex);

	//! Sets global index for a given element
	/** \param localIndex local index
	    \param globalIndex global index
	**/
	void setTriangleIndex(unsigned localIndex, unsigned globalIndex);

	//! Reserves some memory for hosting the triangle references
	/** \param n the number of triangles (references)
	 **/
	bool reserve(size_t n);

	//! Presets the size of the vector used to store triangle references
	/** \param n the number of triangles (references)
	 **/
	bool resize(size_t n);

	//! Returns the associated mesh (never null)
	inline ccMesh* getAssociatedMesh()
	{
		return m_associatedMesh;
	}

	//! Returns the associated mesh (const version, never null)
	inline const ccMesh* getAssociatedMesh() const
	{
		return m_associatedMesh;
	}

	//! Sets the associated mesh
	/** The new mesh becomes the owner of this sub-mesh (#219): the previous one does not delete it any more.
	    \param mesh parent mesh
	    \param unlinkPreviousOne whether to remove any dependency with the previous parent mesh (if any)
	**/
	void setAssociatedMesh(ccMesh& mesh, bool unlinkPreviousOne = true);

	//! The sub-meshes that are deleted with an object though they are not in its sub-tree (#219)
	/** A mesh deletes its sub-meshes with it. These are the sub-meshes of the meshes of the sub-tree of 'object'
	    ('object' included) that are not in this sub-tree. A child that its parent does not delete (no DP_DELETE_OTHER)
	    is not part of the sub-tree here. A view of the tree removes them before it deletes 'object'.
	**/
	static std::vector<ccSubMesh*> DeletedWithFromOutside(const ccHObject& object);

	//! Indexes map for createNewSubMeshFromSelection
	using IndexMap = std::vector<unsigned int>;

	//! Creates a new sub mesh with the visible vertices only
	/** \param removeSelectedTriangles specifies if the faces composed only of 'selected' vertices should be removed or not
	    \param selectedTriangleIndexes a map of the triangles indexes that will be used in the new sub msh (or -1 if they are discarded)
	    \param newRemainingTriangleIndexes if an index map is provided, it will be used to 'translate' global indexes of triangles remaining in the source sub-mesh
	    \return the new sub-mesh if successful
	**/
	ccSubMesh* createNewSubMeshFromSelection(bool                    removeSelectedTriangles,
	                                         const std::vector<int>& selectedTriangleIndexes,
	                                         IndexMap*               newRemainingTriangleIndexes = nullptr);

	//! Creates a new sub mesh with the selected vertices only
	/** Creates a new sub-mesh structure with the vertices that are tagged as "visible" (see ccGenericPointCloud::visibilityArray).
	    \param removeSelectedTriangles specifies if the faces composed only of 'selected' vertices should be removed or not
	    \param selectedTriangleIndexes a map of the triangles indexes that will be used in the new sub msh (or -1 if they are discarded)
	    \param newRemainingTriangleIndexes if an index map is provided, it will be used to 'translate' global indexes of triangles remaining in the source sub-mesh
	    \return the new sub-mesh if successful
	**/
	ccSubMesh* createNewSubMeshFromSelection(bool removeSelectedTriangles, IndexMap* newRemainingTriangleIndexes = nullptr);

  protected:
	// inherited from ccHObject
	bool  toFile_MeOnly(QFile& out, short dataVersion) const override;
	bool  fromFile_MeOnly(QFile& in, LoadingContext& context) override;
	short minimumFileVersion_MeOnly() const override;
	void  onUpdateOf(ccHObject* obj) override;

	//! Container of 3D triangles indexes
	using ReferencesContainer = std::vector<unsigned int>;

	//! Indexes of (some of) the associated mesh triangles
	ReferencesContainer m_triIndexes;

	//! Iterator on the triangles references container
	unsigned m_globalIterator;

	//! Bounding-box
	ccBBox m_bBox;

  private:
	//! The link of a sub-mesh to its mesh: the one writer of the associated mesh
	/** While the link exists, the sub-mesh is in the list of the sub-meshes of the mesh (ccMesh::subMeshes), and the
	    mesh tells the sub-mesh of its updates. The mesh deletes the sub-meshes of its list in its destructor (#219).
	**/
	class MeshLink
	{
	  public:
		MeshLink(ccSubMesh& subMesh, ccMesh& mesh);
		~MeshLink();
		MeshLink(const MeshLink&)            = delete;
		MeshLink& operator=(const MeshLink&) = delete;

		//! Links the sub-mesh to another mesh
		void moveTo(ccMesh& mesh, bool unlinkPreviousOne);

		inline ccMesh* operator->() const
		{
			return m_mesh;
		}
		inline operator ccMesh*() const
		{
			return m_mesh;
		}

	  private:
		void attach();

		ccSubMesh& m_subMesh;
		ccMesh*    m_mesh;
	};

	//! Associated mesh (never null)
	MeshLink m_associatedMesh;

	//! Change stamp of the triangle references (see subMeshStamp)
	mutable ccChangeStamp m_subMeshStamp;
};

//! The parent of the sub-meshes of a file while the file is read (#213)
/** A file gives the mesh of a sub-mesh as an ID: the mesh is known only when every object of the file is read.
    Until then, a sub-mesh of the file is linked to the stand-in mesh of this object (an empty mesh that no tree holds).
    The reader links each sub-mesh to its mesh (ccSubMesh::setAssociatedMesh), then calls discardUnlinked: no sub-mesh
    keeps the stand-in after the load. The destructor calls discardUnlinked too.
    One object per load: ccSerializableObject::LoadingContext holds it, ccHObject::NewForLoading is its one user.
**/
class QCC_DB_LIB_API ccSubMeshLoadParent
{
  public:
	ccSubMeshLoadParent();
	//! Deletes the sub-meshes that are still linked to the stand-in mesh (see discardUnlinked), then the stand-in mesh
	~ccSubMeshLoadParent();

	ccSubMeshLoadParent(const ccSubMeshLoadParent&)            = delete;
	ccSubMeshLoadParent& operator=(const ccSubMeshLoadParent&) = delete;

	//! Makes a sub-mesh linked to the stand-in mesh (the caller owns it)
	ccSubMesh* newSubMesh();

	//! Whether this sub-mesh is still linked to the stand-in mesh (the reader did not give it its mesh)
	bool holds(const ccSubMesh& subMesh) const;

	//! Deletes every sub-mesh that is still linked to the stand-in mesh, with its children
	/** Each one is first removed from its parent in the tree.
	    \param root the root of the loaded tree (or null): set to null when it is one of the deleted objects
	    \return the number of deleted sub-meshes
	**/
	unsigned discardUnlinked(ccHObject*& root);

  private:
	class StandIn;
	//! The stand-in mesh
	std::unique_ptr<StandIn> m_standIn;
};
