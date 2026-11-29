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
// ##########################################################################

// Local
#include "CCAppCommon.h"

// Qt
#include <QWidget>

// System
#include <functional>

class ccHObject;
class QAction;
class QCheckBox;
class QLabel;
class QTimer;
class QTreeWidget;

//! The "GPU memory" panel (#112): every cloud and mesh of the DB tree, in the order of the priority list
/** One row per object that holds a GPU priority (ccGLPriorityObjectsOf: a sub-mesh is part of its parent), drawn or not,
    and one per other owner of the residency found in the tree; sorted by place.
    An object with no rank gets the bottom place when it is first listed (ccGLRankOf, as at its first draw).
    Columns: place, name, VRAM in use, state ("VRAM" or "RAM"), reason (why RAM; hidden by default, shown or hidden from
    the header's right-click menu; persisted).
    A row can be dragged to another place: the new order of the rows becomes the ranks 1..n.
**/
class CCAPPCOMMON_LIB_API ccGPUMemoryPanel : public QWidget
{
	Q_OBJECT

  public:
	//! \param root gives the root of the DB tree (nullptr: no row)
	explicit ccGPUMemoryPanel(std::function<ccHObject*()> root, QWidget* parent = nullptr);

	//! The QSettings key (group "GPUMemoryPanel") of the visibility of the reason column
	static constexpr const char* ShowReasonKey = "showReason";

	//! Updates the rows in place from the DB tree and the residency (a timer calls it every 500 ms while the panel is visible)
	void refresh();

	//! Moves the row 'from' to the place 'to' (0-based), then applies the new order (what a drop does)
	void moveRow(int from, int to);

	//! The end of a drop on the list: applies the new row order only when Qt accepted the drop
	void finishDrop(bool accepted);

	//! Writes the ranks 1..n in the order of the rows and emits priorityChanged() once
	void applyRowOrder();

  Q_SIGNALS:
	//! The order of the priority list or the focus setting changed: the views must redraw
	void priorityChanged();

  protected:
	void showEvent(QShowEvent* event) override;
	void hideEvent(QHideEvent* event) override;

  private:
	//! The object of a unique ID in the tree (nullptr when it is gone)
	ccHObject* lookup(unsigned uniqueID) const;

	//! Shows or hides the reason column, and stores the choice
	void setReasonShown(bool shown);

	std::function<ccHObject*()>         m_root;
	QLabel*                             m_header   = nullptr;
	QAction*                            m_reasonAction = nullptr;
	QTreeWidget*                        m_tree     = nullptr;
	QCheckBox*                          m_focusBox = nullptr;
	QTimer*                             m_timer    = nullptr;
	bool                                m_dragging = false;
};
