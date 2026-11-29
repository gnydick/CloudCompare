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

#include "ccGPUMemoryPanel.h"

// qCC_db
#include <ccGLMemoryResidency.h>
#include <ccGLObjectPriority.h>
#include <ccHObject.h>

// qCC_glWindow
#include <ccGuiParameters.h>

// Qt
#include <QAbstractItemView>
#include <QCheckBox>
#include <QDropEvent>
#include <QGuiApplication>
#include <QHeaderView>
#include <QLabel>
#include <QMetaType>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

// System
#include <algorithm>
#include <map>

namespace
{
	enum Column
	{
		ColPlace = 0,
		ColObject,
		ColVram,
		ColState
	};

	constexpr int OwnerRole = Qt::UserRole;

	//! A tree whose drops report to the panel
	class RowTree : public QTreeWidget
	{
	  public:
		std::function<void()> onDragStart;
		std::function<void()> onDragEnd;
		std::function<void(bool)> onDropped;

	  protected:
		void startDrag(Qt::DropActions supportedActions) override
		{
			if (onDragStart)
			{
				onDragStart();
			}
			QTreeWidget::startDrag(supportedActions);
			if (onDragEnd)
			{
				onDragEnd();
			}
		}

		void dropEvent(QDropEvent* event) override
		{
			event->setAccepted(false); // stays false when Qt rejects the drop
			QTreeWidget::dropEvent(event);
			if (onDropped)
			{
				onDropped(event->isAccepted());
			}
		}
	};

	QString FormatBytes(std::uint64_t bytes)
	{
		constexpr double MiB = 1024.0 * 1024.0;
		if (bytes >= (1ull << 30))
		{
			return QString("%1 GiB").arg(static_cast<double>(bytes) / (MiB * 1024.0), 0, 'f', 2);
		}
		return QString("%1 MiB").arg(static_cast<double>(bytes) / MiB, 0, 'f', 1);
	}

	//! One object: the holders of one owner ID
	struct Row
	{
		std::uint64_t ownerId      = 0;
		std::uint64_t bytes        = 0;
		std::uint64_t refusedBytes = 0;
		std::int64_t  rank         = ccGLMemoryResidency::RankUnset;
	};

	//! The place of an object: its written rank (a drop is seen before the next draw), else the rank of its last draw
	std::int64_t PlaceOf(const ccHObject& object, std::int64_t drawnRank)
	{
		const QVariant value = object.getMetaData(QStringLiteral("gpuRank"));
		switch (value.typeId())
		{
		case QMetaType::Int:
		case QMetaType::UInt:
		case QMetaType::LongLong:
			return value.toLongLong();
		default:
			return drawnRank;
		}
	}
} // namespace

ccGPUMemoryPanel::ccGPUMemoryPanel(std::function<ccHObject*(unsigned)> lookup, QWidget* parent)
    : QWidget(parent)
    , m_lookup(std::move(lookup))
{
	QVBoxLayout* layout = new QVBoxLayout(this);

	m_header = new QLabel(this);
	m_header->setObjectName("gpuMemoryHeaderLabel");
	layout->addWidget(m_header);

	RowTree* tree = new RowTree;
	m_tree        = tree;
	m_tree->setObjectName("gpuMemoryTree");
	m_tree->setColumnCount(4);
	m_tree->setHeaderLabels({"#", tr("Object"), tr("VRAM"), tr("State")});
	m_tree->setRootIsDecorated(false);
	m_tree->setUniformRowHeights(true);
	m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
	m_tree->setDragEnabled(true);
	m_tree->setAcceptDrops(true);
	m_tree->setDropIndicatorShown(true);
	m_tree->setDragDropMode(QAbstractItemView::InternalMove);
	m_tree->header()->setStretchLastSection(false);
	tree->onDragStart = [this]()
	{ m_dragging = true; };
	tree->onDragEnd = [this]()
	{ m_dragging = false; };
	tree->onDropped = [this](bool accepted)
	{ finishDrop(accepted); };
	layout->addWidget(m_tree, 1);

	m_focusBox = new QCheckBox(tr("Focus GPU memory on the selection"), this);
	m_focusBox->setObjectName("gpuFocusSelectionCheckBox");
	m_focusBox->setChecked(ccGui::Parameters().gpuFocusSelection);
	connect(m_focusBox, &QCheckBox::toggled, this, [this](bool state)
	        {
		        ccGui::ParamStruct params = ccGui::Parameters();
		        params.gpuFocusSelection  = state;
		        ccGui::Set(params);
		        params.toPersistentSettings();
		        Q_EMIT priorityChanged(); });
	layout->addWidget(m_focusBox);

	m_timer = new QTimer(this);
	m_timer->setInterval(500);
	connect(m_timer, &QTimer::timeout, this, &ccGPUMemoryPanel::refresh);

	refresh();
}

void ccGPUMemoryPanel::showEvent(QShowEvent* event)
{
	QWidget::showEvent(event);
	refresh();
	m_timer->start();
}

void ccGPUMemoryPanel::hideEvent(QHideEvent* event)
{
	QWidget::hideEvent(event);
	m_timer->stop();
}

void ccGPUMemoryPanel::refresh()
{
	if (m_dragging || (m_tree->underMouse() && QGuiApplication::mouseButtons() != Qt::NoButton))
	{
		return; // the rows must not change under the cursor, or between a press and a drag
	}

	// the settings dialog can change the focus setting
	{
		const bool focus = ccGui::Parameters().gpuFocusSelection;
		if (m_focusBox->isChecked() != focus)
		{
			const QSignalBlocker blocker(m_focusBox);
			m_focusBox->setChecked(focus);
		}
	}

	const ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();

	std::map<std::uint64_t, Row> byOwner;
	for (const ccGLMemoryResidency::HolderInfo& info : residency.snapshot())
	{
		auto it = byOwner.find(info.ownerId);
		if (it == byOwner.end())
		{
			it          = byOwner.emplace(info.ownerId, Row()).first;
			it->second.ownerId = info.ownerId;
		}
		Row& row = it->second;
		row.bytes += info.bytes;
		row.refusedBytes += info.refusedBytes;
		row.rank = std::min(row.rank, info.rank);
	}

	struct Shown
	{
		Row          row;
		ccHObject*   object;
		std::int64_t place;
	};
	std::vector<Shown> shown;
	for (const auto& entry : byOwner)
	{
		ccHObject* object = m_lookup ? m_lookup(static_cast<unsigned>(entry.first)) : nullptr;
		if (object)
		{
			shown.push_back({entry.second, object, PlaceOf(*object, entry.second.rank)});
		}
	}
	std::stable_sort(shown.begin(), shown.end(), [](const Shown& a, const Shown& b)
	                 { return a.place < b.place; });

	// update the rows in place: the selection, the current row and the scroll position stay
	QScrollBar* scroll = m_tree->verticalScrollBar();
	const int   scrollValue = scroll->value();
	const auto  idOf        = [](const QTreeWidgetItem* item)
	{ return item->data(ColObject, OwnerRole).toULongLong(); };
	const QTreeWidgetItem* current    = m_tree->currentItem();
	const qulonglong       currentId  = current ? idOf(current) : 0;
	const QTreeWidgetItem* selected   = m_tree->selectedItems().isEmpty() ? nullptr : m_tree->selectedItems().first();
	const qulonglong       selectedId = selected ? idOf(selected) : 0;
	const QSignalBlocker   blocker(m_tree); // no selection signal while the rows move

	std::map<qulonglong, QTreeWidgetItem*> existing;
	for (int i = m_tree->topLevelItemCount() - 1; i >= 0; --i)
	{
		QTreeWidgetItem* item = m_tree->topLevelItem(i);
		const qulonglong id   = idOf(item);
		bool             keep = false;
		for (const Shown& s : shown)
		{
			if (s.row.ownerId == id)
			{
				keep = true;
				break;
			}
		}
		if (keep)
		{
			existing[id] = item;
		}
		else
		{
			delete m_tree->takeTopLevelItem(i);
		}
	}

	int place = 1;
	for (const Shown& s : shown)
	{
		QString name = s.object->getName();
		if (name.isEmpty())
		{
			name = tr("Unnamed (%1)").arg(s.row.ownerId);
		}
		const QString state = (s.row.bytes > 0)          ? tr("Resident")
		                      : (s.row.refusedBytes > 0) ? tr("From RAM")
		                                                 : tr("Not on GPU");

		QTreeWidgetItem* item = nullptr;
		const auto       it   = existing.find(s.row.ownerId);
		if (it != existing.end())
		{
			item = it->second;
			if (m_tree->indexOfTopLevelItem(item) != place - 1)
			{
				m_tree->takeTopLevelItem(m_tree->indexOfTopLevelItem(item));
				m_tree->insertTopLevelItem(place - 1, item);
			}
		}
		else
		{
			item = new QTreeWidgetItem;
			item->setData(ColObject, OwnerRole, QVariant::fromValue<qulonglong>(s.row.ownerId));
			item->setFlags((item->flags() | Qt::ItemIsDragEnabled) & ~Qt::ItemIsDropEnabled);
			item->setTextAlignment(ColVram, Qt::AlignRight | Qt::AlignVCenter);
			m_tree->insertTopLevelItem(place - 1, item);
		}
		item->setText(ColPlace, QString::number(place));
		item->setText(ColObject, name);
		item->setText(ColVram, FormatBytes(s.row.bytes));
		item->setText(ColState, state);
		++place;
	}

	// a moved row loses its selection state: give it back (exactly the one row)
	m_tree->clearSelection();
	for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
	{
		QTreeWidgetItem* item = m_tree->topLevelItem(i);
		if (selected && idOf(item) == selectedId)
		{
			item->setSelected(true);
		}
		if (current && idOf(item) == currentId)
		{
			m_tree->setCurrentItem(item, 0, QItemSelectionModel::NoUpdate);
		}
	}
	scroll->setValue(scrollValue);
	m_tree->header()->resizeSections(QHeaderView::ResizeToContents);

	const ccGLMemoryBudget& budget = residency.budget();
	m_header->setText(tr("Total %1, in use %2").arg(FormatBytes(budget.limit()), FormatBytes(budget.inUse())));
}

void ccGPUMemoryPanel::moveRow(int from, int to)
{
	const int count = m_tree->topLevelItemCount();
	if (from < 0 || from >= count || to < 0 || to >= count)
	{
		return;
	}
	QTreeWidgetItem* item = m_tree->takeTopLevelItem(from);
	m_tree->insertTopLevelItem(to, item);
	applyRowOrder();
}

void ccGPUMemoryPanel::finishDrop(bool accepted)
{
	if (accepted)
	{
		applyRowOrder();
	}
}

void ccGPUMemoryPanel::applyRowOrder()
{
	std::vector<ccHObject*> ordered;
	for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
	{
		QTreeWidgetItem* item = m_tree->topLevelItem(i);
		item->setText(ColPlace, QString::number(i + 1));
		const unsigned ownerId = static_cast<unsigned>(item->data(ColObject, OwnerRole).toULongLong());
		ordered.push_back(m_lookup ? m_lookup(ownerId) : nullptr);
	}
	ccGLSetRankOrder(ordered, ccGLProcessMemoryResidency());
	Q_EMIT priorityChanged();
}
