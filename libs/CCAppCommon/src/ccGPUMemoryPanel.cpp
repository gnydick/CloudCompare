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
#include <ccGLObjectResidency.h>
#include <ccHObject.h>

// qCC_glWindow
#include <ccGuiParameters.h>

// Qt
#include <QAbstractItemView>
#include <QAction>
#include <QCheckBox>
#include <QDropEvent>
#include <QGuiApplication>
#include <QHeaderView>
#include <QLabel>
#include <QMetaType>
#include <QScrollBar>
#include <QSettings>
#include <QSignalBlocker>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

// System
#include <algorithm>
#include <map>
#include <unordered_map>
#include <unordered_set>

namespace
{
	enum Column
	{
		ColPlace = 0,
		ColObject,
		ColVram,
		ColState,
		ColReason
	};

	const QString SettingsGroup = QStringLiteral("GPUMemoryPanel");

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

	//! The text of the state column: where the data is drawn from
	QString StateText(ccGLResidencyState state)
	{
		switch (state)
		{
		case ccGLResidencyState::Vram:
			return QStringLiteral("VRAM");
		case ccGLResidencyState::RamOverBudget:
		case ccGLResidencyState::RamGpuError:
		case ccGLResidencyState::RamCopyOff:
		case ccGLResidencyState::RamNotDrawn:
		case ccGLResidencyState::RamNoFastPath:
			return QStringLiteral("RAM");
		}
		return QStringLiteral("RAM"); // unreachable: every state is handled above
	}

	//! The text of the reason column: why the data is not in VRAM (empty for a VRAM object)
	QString ReasonText(ccGLResidencyState state)
	{
		switch (state)
		{
		case ccGLResidencyState::Vram:
			return {};
		case ccGLResidencyState::RamOverBudget:
			return QObject::tr("Over budget");
		case ccGLResidencyState::RamGpuError:
			return QObject::tr("GPU error");
		case ccGLResidencyState::RamCopyOff:
			return QObject::tr("GPU copy off");
		case ccGLResidencyState::RamNotDrawn:
			return QObject::tr("Not drawn");
		case ccGLResidencyState::RamNoFastPath:
			return QObject::tr("No fast path");
		}
		return {}; // unreachable: every state is handled above
	}
} // namespace

ccGPUMemoryPanel::ccGPUMemoryPanel(std::function<ccHObject*()> root, QWidget* parent)
    : QWidget(parent)
    , m_root(std::move(root))
{
	QVBoxLayout* layout = new QVBoxLayout(this);

	m_header = new QLabel(this);
	m_header->setObjectName("gpuMemoryHeaderLabel");
	layout->addWidget(m_header);

	RowTree* tree = new RowTree;
	m_tree        = tree;
	m_tree->setObjectName("gpuMemoryTree");
	m_tree->setColumnCount(5);
	m_tree->setHeaderLabels({"#", tr("Object"), tr("VRAM"), tr("State"), tr("Reason")});
	m_tree->setRootIsDecorated(false);
	m_tree->setUniformRowHeights(true);
	m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
	m_tree->setDragEnabled(true);
	m_tree->setAcceptDrops(true);
	m_tree->setDropIndicatorShown(true);
	m_tree->setDragDropMode(QAbstractItemView::InternalMove);
	m_tree->header()->setStretchLastSection(false);
	// the reason column (why an object draws from RAM) is shown or hidden from the header's right-click menu
	m_reasonAction = new QAction(tr("Reason"), this);
	m_reasonAction->setObjectName("gpuMemoryReasonAction");
	m_reasonAction->setCheckable(true);
	{
		QSettings settings;
		settings.beginGroup(SettingsGroup);
		m_reasonAction->setChecked(settings.value(ShowReasonKey, false).toBool());
	}
	m_tree->setColumnHidden(ColReason, !m_reasonAction->isChecked());
	connect(m_reasonAction, &QAction::toggled, this, &ccGPUMemoryPanel::setReasonShown);
	m_tree->header()->addAction(m_reasonAction);
	m_tree->header()->setContextMenuPolicy(Qt::ActionsContextMenu);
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

void ccGPUMemoryPanel::setReasonShown(bool shown)
{
	m_tree->setColumnHidden(ColReason, !shown);
	QSettings settings;
	settings.beginGroup(SettingsGroup);
	settings.setValue(ShowReasonKey, shown);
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

	ccGLMemoryResidency&                                                 residency   = ccGLProcessMemoryResidency();
	const std::map<ccGLResidencyKey::Id, ccGLMemoryResidency::OwnerInfo> owners      = residency.owners();
	const bool                                                           cloudCopies = ccGui::Parameters().useVBOs;

	// every object of the tree that holds a GPU priority, drawn or not (owner ruling: "Everything should have a row if
	// it's in the file"), then the other owners of the residency that the tree holds. One walk of the tree
	const ccGLTreeIndex     index   = ccGLIndexTree(m_root ? m_root() : nullptr);
	std::vector<ccHObject*> objects = index.priorityObjects;
	{
		// by the key of the residency of each object (#267), not by its unique ID: two objects can have one unique ID
		std::unordered_set<ccGLResidencyKey::Id> listed;
		for (const ccHObject* object : objects)
		{
			listed.insert(object->glResidencyKey().id());
		}
		for (const auto& entry : owners)
		{
			const auto it = index.byKey.find(entry.first);
			if (listed.count(entry.first) == 0 && it != index.byKey.end())
			{
				objects.push_back(it->second);
			}
		}
	}

	struct Shown
	{
		ccGLResidencyKey::Id key; //!< the name of the key of the object: what its row stores (its number)
		ccHObject*           object;
		std::uint64_t      bytes;
		ccGLResidencyState state;
		std::int64_t       place;
	};
	std::vector<Shown> shown;
	for (ccHObject* object : objects)
	{
		const ccGLResidencyKey::Id            id    = object->glResidencyKey().id();
		const auto                            it    = owners.find(id);
		const ccGLMemoryResidency::OwnerInfo* owner = (it != owners.end()) ? &it->second : nullptr;
		std::int64_t                          place = PlaceOf(*object, owner ? owner->rank : ccGLMemoryResidency::RankUnset);
		if (place == ccGLMemoryResidency::RankUnset)
		{
			// no rank yet: the bottom place, as at its first draw
			place = ccGLRankOf(*object, residency);
		}
		shown.push_back({id, object, owner ? owner->bytes : 0, ccGLResidencyStateOf(*object, owner, cloudCopies), place});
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

	// the row objects by the number of the key of their object (each one is kept when its object is still listed)
	std::unordered_map<qulonglong, QTreeWidgetItem*> existing;
	QList<QTreeWidgetItem*>                          rows;
	rows.reserve(m_tree->topLevelItemCount());
	for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
	{
		QTreeWidgetItem* item = m_tree->topLevelItem(i);
		existing.emplace(idOf(item), item);
		rows.push_back(item);
	}

	QList<QTreeWidgetItem*> ordered;
	ordered.reserve(static_cast<qsizetype>(shown.size()));
	int place = 1;
	for (const Shown& s : shown)
	{
		QString name = s.object->getName();
		if (name.isEmpty())
		{
			// the unique ID is the label, as before #267 (the key only finds the object)
			name = tr("Unnamed (%1)").arg(s.object->getUniqueID());
		}

		QTreeWidgetItem* item = nullptr;
		const auto       it   = existing.find(s.key.value());
		if (it != existing.end())
		{
			item = it->second;
			existing.erase(it); // kept
		}
		else
		{
			item = new QTreeWidgetItem;
			item->setData(ColObject, OwnerRole, QVariant::fromValue<qulonglong>(s.key.value()));
			item->setFlags((item->flags() | Qt::ItemIsDragEnabled) & ~Qt::ItemIsDropEnabled);
			item->setTextAlignment(ColVram, Qt::AlignRight | Qt::AlignVCenter);
		}
		ordered.push_back(item);
		item->setText(ColPlace, QString::number(place));
		item->setText(ColObject, name);
		item->setText(ColVram, FormatBytes(s.bytes));
		item->setText(ColState, StateText(s.state));
		item->setText(ColReason, ReasonText(s.state));
		++place;
	}

	// the rows in the new order (the same row objects): one pass when the order changed, none when it did not
	if (ordered != rows)
	{
		m_tree->invisibleRootItem()->takeChildren();
		m_tree->addTopLevelItems(ordered);
	}
	for (const auto& gone : existing)
	{
		delete gone.second; // its object is no longer listed (taken out of the tree above)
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
	// one walk of the tree for every row
	const ccGLTreeIndex     index = ccGLIndexTree(m_root ? m_root() : nullptr);
	// a row stores the number of the key of its object (no number gives a key back: the objects by that number)
	std::unordered_map<qulonglong, ccHObject*> byKeyNumber;
	byKeyNumber.reserve(index.byKey.size());
	for (const auto& entry : index.byKey)
	{
		byKeyNumber.emplace(entry.first.value(), entry.second);
	}
	std::vector<ccHObject*> ordered;
	ordered.reserve(static_cast<std::size_t>(m_tree->topLevelItemCount()));
	for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
	{
		QTreeWidgetItem* item = m_tree->topLevelItem(i);
		item->setText(ColPlace, QString::number(i + 1));
		const auto it = byKeyNumber.find(item->data(ColObject, OwnerRole).toULongLong());
		ordered.push_back(it != byKeyNumber.end() ? it->second : nullptr);
	}
	ccGLSetRankOrder(ordered, ccGLProcessMemoryResidency());
	Q_EMIT priorityChanged();
}
