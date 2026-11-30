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
#include "ccGLMemoryResidency.h"
#include "ccLog.h"
#include "qCC_db.h"

// Qt
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QImage>
#include <QMap>
#include <QOpenGLTexture>
#include <QSharedPointer>

// System
#include <cstdint>

//! Smart texture database
class QCC_DB_LIB_API ccMaterialDB : public QObject
{
	Q_OBJECT

  public:
	//! Default constructor
	ccMaterialDB()
	    : m_initialized(false)
	{
	}

	//! Initializes the database (connects the file watcher)
	void init()
	{
		if (!m_initialized)
		{
			connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, &ccMaterialDB::onFileChanged);
			m_initialized = true;
		}
	}

	//! Callback called when a file has changed (deleted, renamed or updated)
	void onFileChanged(const QString& filename)
	{
		if (!m_textures.contains(filename))
		{
			assert(false);
			m_watcher.removePath(filename);
			return;
		}

		if (QFileInfo(filename).exists()) // make sure the image still exists
		{
			ccLog::Warning(tr("File '%1' has been updated").arg(filename));
			QImage image;
			if (image.load(filename))
			{
				// update the texture
				m_textures[filename].image = image;
				m_glTextures.remove(filename); // its bytes go back; the next bind counts the new texture
			}
			else
			{
				ccLog::Warning(tr("Failed to load the new version of the file"));
			}
		}
		else
		{
			ccLog::Warning(tr("File '%1' has been deleted or renamed").arg(filename));
		}
	}

	//! Returns whether the database contains a texture associated with the given filename.
	inline bool hasTexture(const QString& filename) const
	{
		return m_textures.contains(filename);
	}

	//!	Returns the texture associated with the given filename (if any).
	inline QImage getTexture(const QString& filename) const
	{
		return m_textures.contains(filename) ? m_textures[filename].image : QImage();
	}

	//! Add a texture associated with the given filename to the database.
	void addTexture(const QString& filename, const QImage& image)
	{
		if (!m_initialized)
			init();

		if (m_textures.contains(filename))
		{
			++m_textures[filename].counter;
		}
		else
		{
			m_textures[filename].image   = image;
			m_textures[filename].counter = 1;
			m_watcher.addPath(filename);
		}
	}

	//!	Increase the texture counter associated with the given filename.
	void increaseTextureCounter(const QString& filename)
	{
		if (m_textures.contains(filename))
		{
			assert(m_textures[filename].counter >= 1);
			++m_textures[filename].counter;
		}
		else
		{
			assert(false);
		}
	}

	//!	Decrease the texture counter associated with the given filename.
	void releaseTexture(const QString& filename)
	{
		if (m_textures.contains(filename))
		{
			if (m_textures[filename].counter > 1)
			{
				--m_textures[filename].counter;
			}
			else
			{
				removeTexture(filename);
			}
		}
	}

	//!	Remove the texture associated with the given filename from the database.
	void removeTexture(const QString& filename)
	{
		m_textures.remove(filename);
		m_watcher.removePath(filename);
		m_glTextures.remove(filename);
	}

	//! Add an OpenGL texture associated with the given filename to the database.
	/** A texture of a material (its file name is in the database: hasTexture) counts in the GPU memory budget
	    (textureBytes). Another texture (the normal LUT) does not.
	**/
	void addOpenGLTexture(const QString& filename, QSharedPointer<QOpenGLTexture> texture)
	{
		m_glTextures.set(filename, std::move(texture), m_textures.contains(filename));
	}

	//! Remove the OpenGL texture associated with the given filename from the database.
	void removeOpenGLTexture(const QString& filename)
	{
		m_glTextures.remove(filename);
	}

	//!	Returns the OpenGL texture associated with the given filename (if any).
	QSharedPointer<QOpenGLTexture> getOpenGLTexture(const QString& filename) const
	{
		return m_glTextures.get(filename);
	}

	//!	Releases all OpenGL textures associated with the database.
	void releaseAllOpenGLTextures()
	{
		m_glTextures.clear();
	}

	//! Bytes of the OpenGL textures of the materials in the GPU memory budget (B-4, #122)
	/** Width x height x 4 per file name, counted once. They are never an eviction target (owner ruling
	    "Count, never evict"): one pinned reservation of the process residency holds them.
	**/
	std::uint64_t textureBytes() const
	{
		return m_glTextures.bytes();
	}

  private:
	//! The OpenGL textures of the database, and their bytes in the GPU memory budget (B-4, #122)
	/** The only writer of the texture map. Each change counts the material textures again (the sum of the entries) and
	    sets the one pinned reservation to it. So the bytes in the budget are always the bytes of the textures held:
	    one entry per file name, so a texture counts once.
	**/
	class QCC_DB_LIB_API GLTextures
	{
	  public:
		GLTextures();

		GLTextures(const GLTextures&)            = delete;
		GLTextures& operator=(const GLTextures&) = delete;

		//! The texture of 'name' (null when none)
		QSharedPointer<QOpenGLTexture> get(const QString& name) const;
		//! Sets the texture of 'name'; 'counted': a material texture (width x height x 4 bytes in the budget)
		void set(const QString& name, QSharedPointer<QOpenGLTexture> texture, bool counted);
		//! Removes the texture of 'name' (its bytes go back)
		void remove(const QString& name);
		//! Removes every texture (every byte goes back)
		void clear();

		//! Bytes of the counted textures in the budget
		std::uint64_t bytes() const
		{
			return m_reservation.bytes();
		}

	  private:
		struct Entry
		{
			QSharedPointer<QOpenGLTexture> texture;
			std::uint64_t                  bytes = 0; //!< in the budget: 0 for a texture that does not count
		};

		//! Sets the pinned reservation to the sum of the entries; one log line when the textures alone go above the limit
		void recount();

		QMap<QString, Entry>  m_entries;
		ccGLMemoryReservation m_reservation;        //!< pinned: counted, never an eviction target
		bool                  m_aboveLimit = false; //!< the last recount left the textures alone above the limit (logged once)
	};

	GLTextures m_glTextures; //!< OpenGL textures associated with the database

  protected:
	//! Texture information
	struct TextureInfo
	{
		QImage   image;       //!< Texture image
		unsigned counter = 0; //!< Texture counter (number of times the texture is used)
	};

	bool                       m_initialized; //!< Whether the database has been initialized (file watcher connected)
	QFileSystemWatcher         m_watcher;     //!< File system watcher to monitor texture files for changes
	QMap<QString, TextureInfo> m_textures;    //!< Texture information associated with the database
};
