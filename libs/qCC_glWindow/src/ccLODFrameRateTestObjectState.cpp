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
#include <ccDataMemberList.h>
#include <ccDrawableObject.h>
#include <ccHObject.h>
#include <ccPointCloud.h>
#include <ccScalarField.h>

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

#define CC_LOD_SCENE_MEMBERS_OF_ccObject(READ, SKIP)                                              \
	READ(m_name, if (object.nameShownIn3D()) { AddText(scene, object.getName()); })                \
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

	//! The 16 values of a matrix
	void AddMatrix(ccStateSnapshot& scene, const ccGLMatrix& matrix)
	{
		for (int i = 0; i < 16; ++i)
		{
			scene.add(matrix.data()[i]);
		}
	}

	//! A text: its length, then each character
	void AddText(ccStateSnapshot& scene, const QString& text)
	{
		scene.add(text.size());
		for (const QChar c : text)
		{
			scene.add(c.unicode());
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
	CLASS(ccPointCloud, CC_LOD_SCENE_MEMBERS_OF_ccPointCloud(CC_LOD_SCENE_NAME, CC_LOD_SCENE_NAME))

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
