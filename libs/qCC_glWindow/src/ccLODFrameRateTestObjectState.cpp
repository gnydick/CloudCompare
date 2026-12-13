// ##########################################################################
// #                                                                        #
// #                            CLOUDCOMPARE                                #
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
// #          COPYRIGHT: CloudCompare project                               #
// #                                                                        #
// ##########################################################################

#include "ccLODFrameRateTestObjectState.h"

// qCC_db
#include <cc2DLabel.h>
#include <ccCoordinateSystem.h>
#include <ccDataMemberList.h>
#include <ccDrawableObject.h>
#include <ccGenericMesh.h>
#include <ccHObject.h>
#include <ccMaterial.h>
#include <ccMaterialSet.h>
#include <ccMesh.h>
#include <ccPlanarEntityInterface.h>
#include <ccPointCloud.h>
#include <ccPolyline.h>
#include <ccScalarField.h>

// Local
#include "ccLODFrameRateTestViewMembers.h"

// System
#include <vector>

// The lists of the data members (ccDataMemberList.h): one per class, each member of the class in the order of the class.
// READ: the statement that puts the member into 'scene' (through the getter that the draws use).
// SKIP: why no picture depends on the member.
// A member with no entry:
// - ccDrawableObject (the class stays as upstream has it: owner ruling of #264): the compile checks below fail for a
//   member that changes the size of the class; the list has the types for them;
// - every class: the test TestLODFrameRateSceneMembers reads the text of the header, and fails for each member that
//   is not here (also a flag that keeps the size of the class).
// The members of CCCoreLib::PointCloudTpl (the points, the scalar field table) have no list: the scene reads the
// change stamps of the cloud for them (m_pointsStamp, m_currentDisplayedScalarField).
// The members of CCCoreLib::Polyline (the vertex indexes, the closed flag) have no list either (#280). The materials
// of a mesh are read as the identity of their set, and, while the mesh shows them, as the image of the texture of each
// material: the texture DB holds the image by file name, and its file watcher loads a new image when the file changes
// (ccMaterialDB::onFileChanged; #288 review). The other values of a material (its colours) are not read: no user path
// changes a material of a set in place (the one in-place writer of a set, the qSRA map dialog, writes the objects of its
// own view only).
// The list of the view itself: ccLODFrameRateTestViewMembers.h (its reads run in ccGLWindowInterface).

#define CC_LOD_SCENE_MEMBERS_OF_ccObject(READ, SKIP)                                                                              \
	READ(m_name, if (NameIsShown(object)) { AddText(scene, object.getName()); })                                                    \
	READ(m_flags, scene.add(object.isEnabled()))                                                  \
	SKIP(m_metaData, "no draw of the listed classes reads the meta-data")                         \
	READ(m_uniqueID, scene.add(object.getUniqueID()))

#define CC_LOD_SCENE_MEMBERS_OF_ccDrawableObject(READ, SKIP)                                                                       \
	READ(bool, m_visible, scene.add(object.isVisible()))                                                                           \
	READ(bool, m_selected, scene.add(object.isSelected()))                                                                         \
	SKIP(bool, m_lockedVisibility, "a lock of the properties of the object: no draw reads it")                                     \
	READ(bool, m_colorsDisplayed, scene.add(object.colorsShown()))                                                                 \
	READ(bool, m_normalsDisplayed, scene.add(object.normalsShown()))                                                               \
	READ(bool, m_sfDisplayed, scene.add(object.sfShown()))                                                                         \
	READ(ccColor::Rgba, m_tempColor, scene.add(object.getTempColor()))                                                             \
	READ(bool, m_colorIsOverridden, scene.add(object.isColorOverridden()))                                                         \
	READ(ccGLMatrix, m_glTrans, AddMatrix(scene, object.getGLTransformation()))                                                    \
	READ(bool, m_glTransEnabled, scene.add(object.isGLTransEnabled()))                                                             \
	READ(bool, m_showNameIn3D, scene.add(object.nameShownIn3D()))                                                                  \
	SKIP(CCVector3d, m_nameIn3DPos, "the draw of the name writes it: a result of the picture")                                     \
	SKIP(bool, m_nameIn3DPosIsValid, "the draw of the name writes it: a result of the picture")                                    \
	READ(ccGenericGLDisplay*, m_currentDisplay, scene.add(object.getDisplay()))                                                    \
	READ(ccClipPlaneSet, m_clipPlanes, DrawableMembers::AddClipPlanes(scene, object))                                              \
	SKIP(std::vector<ccDrawableObject::DisplayState::Shared>, m_displayStateStack, "saved states: popDisplayState writes them back into the members above")

#define CC_LOD_SCENE_MEMBERS_OF_ccHObject(READ, SKIP)                                                              \
	SKIP(m_parent, "the walk from the roots gives the place of the object (m_children)")                           \
	READ(m_children, AddChildren(scene, object))                                                                   \
	READ(m_selectionBehavior, scene.add(object.getSelectionBehavior()))                                            \
	SKIP(m_dependencies, "the links for the deletion and the update of objects: no draw reads them")               \
	SKIP(m_glTransHistory, "the record of the transformations that were applied: no draw reads it")                \
	SKIP(m_isDeleting, "set in the destructor only")                                                               \
	SKIP(m_glResidencyKey, "the key of the object in the GPU memory residency: it never changes, and it changes no picture")

#define CC_LOD_SCENE_MEMBERS_OF_ccShiftedObject(READ, SKIP)                                              \
	SKIP(m_globalShift, "the coordinates of the files and of the user interface: no draw reads it")      \
	SKIP(m_globalScale, "the coordinates of the files and of the user interface: no draw reads it")

#define CC_LOD_SCENE_MEMBERS_OF_ccGenericPointCloud(READ, SKIP)                          \
	READ(m_pointsVisibility, scene.add(cloud.visibilityStamp().current()))               \
	SKIP(m_visibilityStamp, "the change stamp of m_pointsVisibility: read there")        \
	READ(m_pointSize, scene.add(cloud.getPointSize()))

#define CC_LOD_SCENE_MEMBERS_OF_ccPointCloud(READ, SKIP)                                                                    \
	READ(m_rgbaColors, scene.add(cloud.colorsStamp().current()))                                                            \
	READ(m_normals, scene.add(cloud.normalsStamp().current()))                                                              \
	SKIP(m_decompressedNormals, "computed from m_normals")                                                                  \
	READ(m_sfColorScaleDisplayed, scene.add(cloud.sfColorScaleShown()))                                                     \
	READ(m_currentDisplayedScalarField, AddDisplayedScalarField(scene, cloud))                                              \
	READ(m_currentDisplayedScalarFieldIndex, scene.add(cloud.getCurrentDisplayedScalarFieldIndex()))                        \
	SKIP(m_grids, "the scan grids: no draw reads them")                                                                     \
	SKIP(m_visibilityCheckEnabled, "for the computations (testVisibility): no draw reads it")                               \
	SKIP(m_vboManager, "the GPU copy of the data: the draw builds it from the members of this list")                        \
	SKIP(m_vboReservation, "the GPU copy of the data: the draw builds it from the members of this list")                    \
	SKIP(m_vboStore, "the place of the VBOs in the list of the GPU stores: no draw reads it")                               \
	SKIP(m_glCache, "the GPU copy of the data: the draw builds it from the members of this list")                           \
	SKIP(m_lastDrawPath, "the draw writes it: a result of the picture")                                                     \
	SKIP(m_vboReleaseCount, "a count for the tests: no draw reads it")                                                      \
	READ(m_pointsStamp, scene.add(cloud.pointsStamp().current()))                                                           \
	SKIP(m_colorsStamp, "the change stamp of m_rgbaColors: read there")                                                     \
	SKIP(m_normalsStamp, "the change stamp of m_normals: read there")                                                       \
	READ(m_lod, scene.add(cloud.hasUsableLOD()); scene.add(cloud.hasBrokenLOD()))                                           \
	READ(m_useLODRendering, scene.add(cloud.useLODRendering()))                                                             \
	SKIP(m_fwfDescriptors, "the waveform data: no draw reads it")                                                           \
	SKIP(m_fwfWaveforms, "the waveform data: no draw reads it")                                                             \
	SKIP(m_fwfData, "the waveform data: no draw reads it")                                                                  \
	READ(m_normalsDrawnAsLines, scene.add(cloud.normalsAreDrawn()))                                                         \
	SKIP(m_warnedShortNormalLines, "one warning per cloud: no draw reads it for the picture")

// #280: the classes of a mesh, of a polyline and of a label (their base classes have the lists above)
#define CC_LOD_SCENE_MEMBERS_OF_ccGenericMesh(READ, SKIP)                                                               \
	READ(m_triNormsShown, scene.add(mesh.triNormsShown()))                                                              \
	READ(m_materialsShown, scene.add(mesh.materialsShown()))                                                            \
	READ(m_showWired, scene.add(mesh.isShownAsWire()))                                                                  \
	READ(m_stippling, scene.add(mesh.stipplingEnabled()))                                                               \
	READ(m_forceSunLightOn, scene.add(GenericMeshMembers::ForceSunLightOn(mesh)))                                       \
	SKIP(m_warnedShortTables, "the tables that a warning already named: no draw reads it for the picture")              \
	SKIP(m_indexCache, "the GPU copy of the data: the draw builds it from the members of the lists")                    \
	SKIP(m_drawCuts, "the draw writes it: a result of the picture")                                                     \
	SKIP(m_cachedDrawWarnings, "one warning per mesh: no draw reads it for the picture")                                \
	SKIP(m_hasUniqueMaterial, "computed from the material indexes (m_triMtlIndexes of ccMesh)")                         \
	SKIP(m_lastDrawPath, "the draw writes it: a result of the picture")

#define CC_LOD_SCENE_MEMBERS_OF_ccMesh(READ, SKIP)                                                                      \
	READ(m_associatedCloud, scene.add(mesh.getAssociatedCloud()))                                                       \
	READ(m_triNormals, scene.add(mesh.getTriNormsTable().get()); scene.add(mesh.triNormalsStamp().current()))           \
	READ(m_texCoords, scene.add(mesh.getTexCoordinatesTable().get()); scene.add(mesh.texCoordsStamp().current()))       \
	READ(m_materials, AddMaterials(scene, mesh))                                                                        \
	READ(m_triVertIndexes, scene.add(mesh.size()); scene.add(mesh.trianglesStamp().current()))                          \
	SKIP(m_globalIterator, "the place of a walk of the triangles: no draw reads it for the picture")                    \
	SKIP(m_currentTriangle, "the triangle of a walk of the triangles: no draw reads it for the picture")                \
	SKIP(m_bBox, "computed from the vertices (the lists of their cloud)")                                               \
	READ(m_triMtlIndexes, scene.add(mesh.getTriangleMtlIndexesTable().get()); scene.add(mesh.materialIndexStamp().current())) \
	SKIP(m_texCoordIndexes, "its change stamp is m_texCoordsStamp: read at m_texCoords")                                \
	SKIP(m_triNormalIndexes, "its change stamp is m_triNormalsStamp: read at m_triNormals")                             \
	SKIP(m_trianglesStamp, "the change stamp of m_triVertIndexes: read there")                                          \
	SKIP(m_triNormalsStamp, "the change stamp of m_triNormals and m_triNormalIndexes: read at m_triNormals")            \
	SKIP(m_texCoordsStamp, "the change stamp of m_texCoords and m_texCoordIndexes: read at m_texCoords")                \
	SKIP(m_materialIndexStamp, "the change stamp of m_triMtlIndexes: read there")                                       \
	SKIP(m_vertexCache, "the GPU copy of the data: the draw builds it from the members of the lists")

#define CC_LOD_SCENE_MEMBERS_OF_ccPolyline(READ, SKIP)                                       \
	READ(m_rgbColor, scene.add(polyline.getColor()))                                         \
	READ(m_width, scene.add(polyline.getWidth()))                                            \
	READ(m_mode2D, scene.add(polyline.is2DMode()))                                           \
	READ(m_foreground, scene.add(PolylineMembers::Foreground(polyline)))                     \
	READ(m_showVertices, scene.add(polyline.verticesShown()))                                \
	READ(m_vertMarkWidth, scene.add(polyline.getVertexMarkerWidth()))                        \
	READ(m_showArrow, PolylineMembers::AddArrow(scene, polyline))                            \
	SKIP(m_arrowLength, "read at m_showArrow")                                               \
	SKIP(m_arrowIndex, "read at m_showArrow")

#define CC_LOD_SCENE_MEMBERS_OF_cc2DLabel(READ, SKIP)                                                       \
	READ(m_pickedPoints, AddPickedPoints(scene, label))                                                     \
	READ(m_showFullBody, scene.add(label.isCollapsed()))                                                    \
	SKIP(m_labelROI, "the draw writes it: a result of the picture")                                         \
	READ(m_screenPos, scene.add(label.getPosition()))                                                       \
	SKIP(m_lastScreenPos, "the draw writes it: a result of the picture")                                    \
	READ(m_dispPointsLegend, scene.add(label.isPointLegendDisplayed()))                                     \
	READ(m_dispIn2D, scene.add(label.isDisplayedIn2D()))                                                    \
	READ(m_relMarkerScale, scene.add(LabelMembers::RelativeMarkerScale(label)))

// #288: the class of a coordinate system (its base classes are mesh classes), and the class of the normal vector of a
// plane and of a facet. Each draw reads each member: ccCoordinateSystem::drawMeOnly, ccPlane::drawMeOnly, ccFacet::drawMeOnly
#define CC_LOD_SCENE_MEMBERS_OF_ccCoordinateSystem(READ, SKIP)                     \
	READ(m_DisplayScale, scene.add(coordinateSystem.getDisplayScale()))            \
	READ(m_width, scene.add(coordinateSystem.getAxisWidth()))                      \
	READ(m_showAxisPlanes, scene.add(coordinateSystem.axisPlanesAreShown()))       \
	READ(m_showAxisLines, scene.add(coordinateSystem.axisLinesAreShown()))

#define CC_LOD_SCENE_MEMBERS_OF_ccPlanarEntityInterface(READ, SKIP) \
	READ(m_showNormalVector, scene.add(planar.normalVectorIsShown()))

namespace
{
	// the compile checks of the list of ccDrawableObject: its size, then the type of each member
	CC_DATA_MEMBERS_FILL(ccDrawableObject, DrawableMirror, CC_LOD_SCENE_MEMBERS_OF_ccDrawableObject);

	//! The members of ccDrawableObject by name: the type checks of the list, and the read of a member with no getter
	CC_DATA_MEMBERS_HAVE_THE_TYPES_OF(ccDrawableObject, DrawableMembersBase, CC_LOD_SCENE_MEMBERS_OF_ccDrawableObject);

	struct DrawableMembers : DrawableMembersBase
	{
		//! The clipping planes of an object: their number, then each equation (the class has no getter for them)
		static void AddClipPlanes(ccStateSnapshot& scene, const ccDrawableObject& object)
		{
			const ccClipPlaneSet& planes = object.*(&DrawableMembers::m_clipPlanes);
			scene.add(planes.size());
			for (const ccClipPlane& plane : planes)
			{
				scene.add(plane.equation.u);
			}
		}
	};

	//! Whether the picture of an object shows its name
	/** The name in 3D, or the name of a label of 1 point: its 2D title and its point legend show it (cc2DLabel::getTitle,
	    cc2DLabel::drawMeOnly3D). The title of a point with a scalar field shows the value: the name is read then too
	    (the safe side). **/
	bool NameIsShown(const ccHObject& object)
	{
		if (object.nameShownIn3D())
		{
			return true;
		}
		// the type bits first: a cast per object costs time in each read of the scene
		const cc2DLabel* const label = object.isKindOf(CC_TYPES::LABEL_2D) ? dynamic_cast<const cc2DLabel*>(&object) : nullptr;
		return label && label->size() == 1 && (label->isDisplayedIn2D() || label->isPointLegendDisplayed());
	}

	//! The members of ccGenericMesh with no getter
	struct GenericMeshMembers : ccGenericMesh
	{
		static bool ForceSunLightOn(const ccGenericMesh& mesh)
		{
			return mesh.*(&GenericMeshMembers::m_forceSunLightOn);
		}
	};

	//! The members of ccPolyline with no getter
	struct PolylineMembers : ccPolyline
	{
		static bool Foreground(const ccPolyline& polyline)
		{
			return polyline.*(&PolylineMembers::m_foreground);
		}

		//! The arrow of a polyline: whether it shows one, its length and its vertex
		static void AddArrow(ccStateSnapshot& scene, const ccPolyline& polyline)
		{
			scene.add(polyline.*(&PolylineMembers::m_showArrow));
			scene.add(polyline.*(&PolylineMembers::m_arrowLength));
			scene.add(polyline.*(&PolylineMembers::m_arrowIndex));
		}
	};

	//! The members of cc2DLabel with no getter
	struct LabelMembers : cc2DLabel
	{
		static float RelativeMarkerScale(const cc2DLabel& label)
		{
			return label.*(&LabelMembers::m_relMarkerScale);
		}
	};

	//! The picked points of a label: their number, then the object, the index and the place of each one
	/** Not pos2D and markerScale: the draw writes them (a result of the picture). **/
	void AddPickedPoints(ccStateSnapshot& scene, const cc2DLabel& label)
	{
		scene.add(label.size());
		for (unsigned i = 0; i < label.size(); ++i)
		{
			const cc2DLabel::PickedPoint& point = label.getPickedPoint(i);
			scene.add(point._cloud);
			scene.add(point._mesh);
			scene.add(point.index);
			scene.add(point.uv);
			scene.add(point.entityCenterPoint);
		}
	}

	//! The materials of a mesh: their set, then, while the mesh shows them, the image of the texture of each one
	/** The image comes from the texture DB by the file name of the material (ccMaterial::getTexture): a new image of
	    the file (the file watcher of the DB) has another cache key. **/
	void AddMaterials(ccStateSnapshot& scene, const ccMesh& mesh)
	{
		const ccMaterialSet::Shared set = mesh.getMaterialSet();
		scene.add(set.get());
		if (!set || !mesh.materialsShown())
		{
			return;
		}
		scene.add(set->size());
		for (const ccMaterial::CShared& material : *set)
		{
			scene.add(material ? material->getTexture().cacheKey() : 0);
		}
	}

	//! The 16 values of a matrix
	void AddMatrix(ccStateSnapshot& scene, const ccGLMatrix& matrix)
	{
		for (int i = 0; i < 16; ++i)
		{
			scene.add(matrix.data()[i]);
		}
	}

	//! The displayed scalar field of a cloud: which one, and its change stamp (its values and its display parameters)
	void AddDisplayedScalarField(ccStateSnapshot& scene, const ccPointCloud& cloud)
	{
		const ccScalarField::Shared sf = cloud.getCurrentDisplayedScalarField();
		scene.add(sf.get());
		if (sf)
		{
			scene.add(sf->changeStamp().current());
		}
	}

	//! The children of an object: their number, then each one in the order of the object
	void AddChildren(ccStateSnapshot& scene, const ccHObject& object)
	{
		const unsigned childCount = object.getChildrenNumber();
		scene.add(childCount);
		for (unsigned i = 0; i < childCount; ++i)
		{
			ccLODFrameRateTestObjectState::AddTo(scene, *object.getChild(i));
		}
	}

} // namespace

void ccLODFrameRateTestObjectState::AddText(ccStateSnapshot& scene, const QString& text)
{
	scene.add(text.size());
	for (const QChar c : text)
	{
		scene.add(c.unicode());
	}
}

// the code of a list for the scene: the read of each member that has one
#define CC_LOD_SCENE_READ(name, ...) __VA_ARGS__;
#define CC_LOD_SCENE_SKIP(name, why)
#define CC_LOD_SCENE_READ_TYPED(type, name, ...) __VA_ARGS__;
#define CC_LOD_SCENE_SKIP_TYPED(type, name, why)

void ccLODFrameRateTestObjectState::AddTo(ccStateSnapshot& scene, const ccHObject& object)
{
	CC_LOD_SCENE_MEMBERS_OF_ccObject(CC_LOD_SCENE_READ, CC_LOD_SCENE_SKIP)
	CC_LOD_SCENE_MEMBERS_OF_ccDrawableObject(CC_LOD_SCENE_READ_TYPED, CC_LOD_SCENE_SKIP_TYPED)
	CC_LOD_SCENE_MEMBERS_OF_ccShiftedObject(CC_LOD_SCENE_READ, CC_LOD_SCENE_SKIP)
	if (object.isKindOf(CC_TYPES::POINT_CLOUD))
	{
		const ccGenericPointCloud& cloud = static_cast<const ccGenericPointCloud&>(object);
		CC_LOD_SCENE_MEMBERS_OF_ccGenericPointCloud(CC_LOD_SCENE_READ, CC_LOD_SCENE_SKIP)
	}
	if (object.isA(CC_TYPES::POINT_CLOUD))
	{
		const ccPointCloud& cloud = static_cast<const ccPointCloud&>(object);
		CC_LOD_SCENE_MEMBERS_OF_ccPointCloud(CC_LOD_SCENE_READ, CC_LOD_SCENE_SKIP)
	}
	// #280: the class of the object picks the lists (a class derived from one of them has its lists too). The type
	// bits come first: they keep the bits of the base class, and a cast per object costs time in each read of the scene
	const bool aMesh = object.isKindOf(CC_TYPES::MESH);
	if (const ccGenericMesh* const genericMesh = aMesh ? dynamic_cast<const ccGenericMesh*>(&object) : nullptr)
	{
		const ccGenericMesh& mesh = *genericMesh;
		CC_LOD_SCENE_MEMBERS_OF_ccGenericMesh(CC_LOD_SCENE_READ, CC_LOD_SCENE_SKIP)
	}
	if (const ccMesh* const fullMesh = aMesh ? dynamic_cast<const ccMesh*>(&object) : nullptr)
	{
		const ccMesh& mesh = *fullMesh;
		CC_LOD_SCENE_MEMBERS_OF_ccMesh(CC_LOD_SCENE_READ, CC_LOD_SCENE_SKIP)
	}
	if (const ccPolyline* const anyPolyline = object.isKindOf(CC_TYPES::POLY_LINE) ? dynamic_cast<const ccPolyline*>(&object) : nullptr)
	{
		const ccPolyline& polyline = *anyPolyline;
		CC_LOD_SCENE_MEMBERS_OF_ccPolyline(CC_LOD_SCENE_READ, CC_LOD_SCENE_SKIP)
	}
	if (const cc2DLabel* const anyLabel = object.isKindOf(CC_TYPES::LABEL_2D) ? dynamic_cast<const cc2DLabel*>(&object) : nullptr)
	{
		const cc2DLabel& label = *anyLabel;
		CC_LOD_SCENE_MEMBERS_OF_cc2DLabel(CC_LOD_SCENE_READ, CC_LOD_SCENE_SKIP)
	}
	// #288
	if (const ccCoordinateSystem* const anyCoordinateSystem = object.isKindOf(CC_TYPES::COORDINATESYSTEM) ? dynamic_cast<const ccCoordinateSystem*>(&object) : nullptr)
	{
		const ccCoordinateSystem& coordinateSystem = *anyCoordinateSystem;
		CC_LOD_SCENE_MEMBERS_OF_ccCoordinateSystem(CC_LOD_SCENE_READ, CC_LOD_SCENE_SKIP)
	}
	// the planar classes are a plane and a facet (ccHObjectCaster::ToPlanarEntity); the interface is not a ccHObject
	const bool aPlanarEntity = object.isKindOf(CC_TYPES::PLANE) || object.isKindOf(CC_TYPES::FACET);
	if (const ccPlanarEntityInterface* const anyPlanar = aPlanarEntity ? dynamic_cast<const ccPlanarEntityInterface*>(&object) : nullptr)
	{
		const ccPlanarEntityInterface& planar = *anyPlanar;
		CC_LOD_SCENE_MEMBERS_OF_ccPlanarEntityInterface(CC_LOD_SCENE_READ, CC_LOD_SCENE_SKIP)
	}
	// the children come last: the state of an object, then the objects below it
	CC_LOD_SCENE_MEMBERS_OF_ccHObject(CC_LOD_SCENE_READ, CC_LOD_SCENE_SKIP)
}

// the code of a list for the checks: the name of each member
#define CC_LOD_SCENE_NAME(name, ...) << #name
#define CC_LOD_SCENE_NAME_TYPED(type, name, ...) << #name

//! Calls CLASS(name of the class, its list as names) for each class with a list
#define CC_LOD_SCENE_LISTED_CLASSES(CLASS)                                                                                            \
	CLASS(ccObject, CC_LOD_SCENE_MEMBERS_OF_ccObject(CC_LOD_SCENE_NAME, CC_LOD_SCENE_NAME))                                           \
	CLASS(ccDrawableObject, CC_LOD_SCENE_MEMBERS_OF_ccDrawableObject(CC_LOD_SCENE_NAME_TYPED, CC_LOD_SCENE_NAME_TYPED))               \
	CLASS(ccHObject, CC_LOD_SCENE_MEMBERS_OF_ccHObject(CC_LOD_SCENE_NAME, CC_LOD_SCENE_NAME))                                         \
	CLASS(ccShiftedObject, CC_LOD_SCENE_MEMBERS_OF_ccShiftedObject(CC_LOD_SCENE_NAME, CC_LOD_SCENE_NAME))                             \
	CLASS(ccGenericPointCloud, CC_LOD_SCENE_MEMBERS_OF_ccGenericPointCloud(CC_LOD_SCENE_NAME, CC_LOD_SCENE_NAME))                     \
	CLASS(ccPointCloud, CC_LOD_SCENE_MEMBERS_OF_ccPointCloud(CC_LOD_SCENE_NAME, CC_LOD_SCENE_NAME))                                   \
	CLASS(ccGenericMesh, CC_LOD_SCENE_MEMBERS_OF_ccGenericMesh(CC_LOD_SCENE_NAME, CC_LOD_SCENE_NAME))                                 \
	CLASS(ccMesh, CC_LOD_SCENE_MEMBERS_OF_ccMesh(CC_LOD_SCENE_NAME, CC_LOD_SCENE_NAME))                                               \
	CLASS(ccPolyline, CC_LOD_SCENE_MEMBERS_OF_ccPolyline(CC_LOD_SCENE_NAME, CC_LOD_SCENE_NAME))                                       \
	CLASS(cc2DLabel, CC_LOD_SCENE_MEMBERS_OF_cc2DLabel(CC_LOD_SCENE_NAME, CC_LOD_SCENE_NAME))                                         \
	CLASS(ccCoordinateSystem, CC_LOD_SCENE_MEMBERS_OF_ccCoordinateSystem(CC_LOD_SCENE_NAME, CC_LOD_SCENE_NAME))                       \
	CLASS(ccPlanarEntityInterface, CC_LOD_SCENE_MEMBERS_OF_ccPlanarEntityInterface(CC_LOD_SCENE_NAME, CC_LOD_SCENE_NAME))             \
	CLASS(ccGLWindowInterface, CC_LOD_SCENE_MEMBERS_OF_ccGLWindowInterface(CC_LOD_SCENE_NAME, CC_LOD_SCENE_NAME))

QStringList ccLODFrameRateTestObjectState::ListedClasses()
{
#define CC_LOD_SCENE_CLASS_NAME(Class, names) << #Class
	return QStringList() CC_LOD_SCENE_LISTED_CLASSES(CC_LOD_SCENE_CLASS_NAME);
#undef CC_LOD_SCENE_CLASS_NAME
}

QStringList ccLODFrameRateTestObjectState::ListedMembers(const QString& className)
{
#define CC_LOD_SCENE_CLASS_MEMBERS(Class, names) \
	if (className == #Class)                     \
	{                                            \
		return QStringList() names;              \
	}
	CC_LOD_SCENE_LISTED_CLASSES(CC_LOD_SCENE_CLASS_MEMBERS)
#undef CC_LOD_SCENE_CLASS_MEMBERS
	return {};
}
