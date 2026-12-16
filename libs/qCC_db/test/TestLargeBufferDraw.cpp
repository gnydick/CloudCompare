// ##########################################################################
// #                                                                        #
// #                               QCC_DB                                   #
// #                                                                        #
// #  This program is free software; you can redistribute it and/or modify  #
// #  it under the terms of the GNU Library General Public License as       #
// #  published by the Free Software Foundation; version 2 or later of the  #
// #  License.                                                              #
// #                                                                        #
// #  This program is distributed in the hope that it will be useful,       #
// #  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
// #  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          #
// #  GNU General Public License for more details.                          #
// #                                                                        #
// ##########################################################################

// GPU buffers above 4 GiB: is the data after byte 2^32 drawn? (#305). ccGLBufferSlot::upload and rebuild write a buffer of 2^32 bytes
// or more on the sliced route (ccGLBufferSlot::RouteOfWrite); the cached draws here go through it.
// Runs only with CC_TEST_LARGE_GL=1: each function needs up to about 6 GiB of video memory and 10 GiB of RAM.
// Opted in, a lack of memory fails the function (it never passes by a skip).
//
// The cached draws (cloud, mesh): element i of a buffer of n elements lands in the column floor(i * 256 / n) of a
// 256 x 256 lattice (row i % 256). The data is in order, so the elements after byte 2^32 are the right-hand columns,
// which no element before byte 2^32 touches. The image must equal the image of the full lattice (one element per cell).
// A cut shows as blank right-hand columns: the last drawn column gives where the cut is. A read back of the GPU buffer
// (glGetBufferSubData) is printed beside it: it tells a wrong content from a cut draw only when it differs.
//
// The raw probe: one buffer of 16-byte vertices, drawn with glDrawArrays, counted by GL_SAMPLES_PASSED (one fragment per
// point) and by the pixels of a head position and a tail position. Its rows: written by glBufferSubData slices or by one
// write-only mapping (the mapped route of ccGLBufferSlot::upload, which upload no longer takes at 2^32 bytes or more), read by
// glVertexPointer (the octree cache) or by a generic attribute and a program (the cloud and mesh caches). The mapped rows are
// a record of the driver: their failure is expected (QEXPECT_FAIL), and an unexpected pass fails them (the rule may then go).

// qCC_db
#include <ccGLBufferSlot.h>
#include <ccGLMemoryResidency.h>
#include <ccMesh.h>
#include <ccMeshGLCache.h>
#include <ccNormalVectors.h>
#include <ccOctree.h>
#include <ccOctreeProxy.h>
#include <ccPointCloud.h>
#include <ccPointCloudGLCache.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "GLCacheTestAccess.h"
#include "GLTestHarness.h"
#include "StoresOfTests.h"

// Qt
#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QOpenGLFramebufferObject>
#include <QOpenGLShaderProgram>
#include <QStringList>
#include <QTest>

// System
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace
{
	using CachedDrawTestHelpers::DifferingPixels;
	using CachedDrawTestHelpers::FixedFrame;

	constexpr std::uint64_t FourGiB = 4294967296ull;

	//! The lattice: Columns x Rows cells
	constexpr unsigned Columns = 256;
	constexpr unsigned Rows    = 256;
	//! The control drops the last ControlDroppedColumns columns
	constexpr unsigned ControlDroppedColumns = 16;

	//! Cloud: 380,000,000 points x 12 B = 4,560,000,000 B of positions (2^32 is at 94.2% of the buffer)
	constexpr unsigned CloudCount = 380000000u;
	//! Indexed mesh: 380,000,000 triangles x 12 B = 4,560,000,000 B of indexes (TrianglesIndexed)
	constexpr unsigned IndexedTriangleCount = 380000000u;
	//! Expanded mesh: 128,000,000 triangles x 36 B = 4,608,000,000 B of positions (ExpPosition; 2^32 at 93.2%)
	constexpr unsigned ExpandedTriangleCount = 128000000u;

	//! Octree: a 256 x 256 x 256 lattice of points, one per cell at level 8: 16,777,216 cells x 288 B = 4,831,838,208 B of
	//! wire lines (WireLines: 24 vertices x 12 B per cell; 2^32 at 88.9%)
	constexpr unsigned OctreeSide  = 256;
	constexpr int      OctreeLevel = 8;
	//! Bytes per cell of the WireLines buffer (ccOctreeBufferKind::WireLines: 24 x 3 GL_FLOAT)
	constexpr std::uint64_t WireBytesPerCell = 24 * 3 * 4;

	//! The column of the element i of n
	unsigned ColumnOf(std::uint64_t i, std::uint64_t n)
	{
		return static_cast<unsigned>((i * Columns) / n);
	}

	//! The row of the element i
	unsigned RowOf(std::uint64_t i)
	{
		return static_cast<unsigned>(i % Rows);
	}

	//! The box of every render: the same view for the large entity, its reference and the control
	ccBBox ViewBox()
	{
		return ccBBox(CCVector3(-1, -1, -1), CCVector3(Columns + 1, Rows + 1, 1), true);
	}

	//! Draws the entity in a FixedFrame of ViewBox (cached draws on)
	QImage RenderInViewBox(GLTestHarness& h, ccHObject& entity)
	{
		FixedFrame frame(entity, ViewBox());
		return RenderWithViewRule(h, frame);
	}

	//! First and last image column with a drawn pixel (-1, -1 when none)
	std::pair<int, int> DrawnColumns(const QImage& image)
	{
		const QImage blank = GLTestHarness::BlankImage();
		int          first = -1;
		int          last  = -1;
		for (int x = 0; x < image.width(); ++x)
		{
			for (int y = 0; y < image.height(); ++y)
			{
				if (image.pixel(x, y) != blank.pixel(x, y))
				{
					if (first < 0)
					{
						first = x;
					}
					last = x;
					break;
				}
			}
		}
		return {first, last};
	}

	//! One line that says how much of the lattice the image shows, against the reference, and where the cut is
	QString CoverageLine(const QImage& image, const QImage& reference, std::uint64_t bufferBytes)
	{
		const std::pair<int, int> got = DrawnColumns(image);
		const std::pair<int, int> ref = DrawnColumns(reference);
		const int                 width = ref.second - ref.first + 1;
		const double              drawn = (got.second < 0 || width <= 0) ? 0.0 : static_cast<double>(got.second - ref.first + 1) / width;
		return QString("differing pixels %1; drawn image columns [%2, %3] of the reference [%4, %5]; "
		               "drawn to about %6% of the buffer (~%7 of %8 bytes); 2^32 is at %9%")
		    .arg(DifferingPixels(image, reference))
		    .arg(got.first)
		    .arg(got.second)
		    .arg(ref.first)
		    .arg(ref.second)
		    .arg(drawn * 100.0, 0, 'f', 1)
		    .arg(static_cast<double>(bufferBytes) * drawn, 0, 'f', 0)
		    .arg(bufferBytes)
		    .arg(100.0 * static_cast<double>(FourGiB) / static_cast<double>(bufferBytes), 0, 'f', 1);
	}

	//! A cloud of the elements i < kept of n: the point i at (column, row, 0). Null if an allocation fails.
	std::unique_ptr<ccPointCloud> MakeColumnCloud(unsigned n, unsigned kept)
	{
		auto cloud = std::make_unique<ccPointCloud>(QString());
		if (!cloud->reserve(kept))
		{
			return nullptr;
		}
		for (unsigned i = 0; i < kept; ++i)
		{
			cloud->addPoint(CCVector3(static_cast<PointCoordinateType>(ColumnOf(i, n)), static_cast<PointCoordinateType>(RowOf(i)), 0));
		}
		cloud->setPointSize(1);
		return cloud;
	}

	//! A cloud of the points (x + 0.5, y + 0.5, z + 0.5) of the lattice OctreeSide^3 that 'keep' takes, and of its two far
	//! corners (so every cloud of this kind has the same octree box). Null if an allocation fails.
	template <class Keep>
	std::unique_ptr<ccPointCloud> MakeLatticeCloud(Keep keep)
	{
		auto cloud = std::make_unique<ccPointCloud>(QString());
		if (!cloud->reserve(OctreeSide * OctreeSide * OctreeSide))
		{
			return nullptr;
		}
		for (unsigned z = 0; z < OctreeSide; ++z)
		{
			for (unsigned y = 0; y < OctreeSide; ++y)
			{
				for (unsigned x = 0; x < OctreeSide; ++x)
				{
					const bool corner = (x == y && y == z && (x == 0 || x == OctreeSide - 1));
					if (corner || keep(x, y, z))
					{
						cloud->addPoint(CCVector3(x + 0.5f, y + 0.5f, z + 0.5f));
					}
				}
			}
		}
		return cloud;
	}

	//! The cached draw (GPU copies on) or the old-path draw (off) of a WIRE octree of 'cloud' at OctreeLevel
	/** \param path set to the path that drew **/
	QImage DrawWireOctree(GLTestHarness& h, ccPointCloud& cloud, bool gpuCopies, ccOctree::DrawPath& path, unsigned& cells)
	{
		ccOctree::Shared octree(new ccOctree(&cloud));
		if (octree->build() <= 0)
		{
			return {};
		}
		octree->setDisplayedLevel(OctreeLevel);
		octree->setDisplayMode(ccOctree::WIRE);
		cells = octree->getCellNumber(static_cast<unsigned char>(OctreeLevel));

		ccGLCacheTestAccess::SetCloudCacheEnabled(gpuCopies);
		ccOctreeProxy proxy(octree, QString()); // no name: no PNG file
		proxy.setVisible(true);
		h.context().drawingFlags = CC_DRAW_3D;
		const QImage image       = RenderWithViewRule(h, proxy);
		path                     = octree->lastDrawPath();
		ccGLCacheTestAccess::SetCloudCacheEnabled(true);
		return image;
	}

	//! Lit pixels of an image (not the clear color)
	int LitPixels(const QImage& image)
	{
		const QImage blank = GLTestHarness::BlankImage();
		int          lit   = 0;
		for (int y = 0; y < image.height(); ++y)
		{
			for (int x = 0; x < image.width(); ++x)
			{
				if (image.pixel(x, y) != blank.pixel(x, y))
				{
					++lit;
				}
			}
		}
		return lit;
	}

	//! The vertex of the lattice corner (c, r): (Columns + 1) x (Rows + 1) corners
	unsigned Corner(unsigned c, unsigned r)
	{
		return r * (Columns + 1) + c;
	}

	//! A mesh of the triangles t < kept of n: the triangle t covers half of the cell (column, row). Null if an allocation fails.
	/** The vertices: the corners of the lattice (a child cloud, owned by the mesh). With 'triNormals', every triangle has
	    the normal (0, 0, 1) as its per-triangle normal (the expanded layout when the normals are shown).
	**/
	std::unique_ptr<ccMesh> MakeColumnMesh(unsigned n, unsigned kept, bool triNormals)
	{
		ccPointCloud* corners = new ccPointCloud(QString());
		auto          mesh    = std::make_unique<ccMesh>(corners);
		mesh->setName(QString()); // no PNG file
		mesh->addChild(corners);
		if (!corners->reserve((Columns + 1) * (Rows + 1)))
		{
			return nullptr;
		}
		for (unsigned r = 0; r <= Rows; ++r)
		{
			for (unsigned c = 0; c <= Columns; ++c)
			{
				corners->addPoint(CCVector3(static_cast<PointCoordinateType>(c), static_cast<PointCoordinateType>(r), 0));
			}
		}
		if (!mesh->reserve(kept))
		{
			return nullptr;
		}
		for (unsigned t = 0; t < kept; ++t)
		{
			const unsigned c = ColumnOf(t, n);
			const unsigned r = RowOf(t);
			mesh->addTriangle(Corner(c, r), Corner(c + 1, r), Corner(c + 1, r + 1));
		}
		if (triNormals)
		{
			NormsIndexesTableType::Shared normals = std::make_shared<NormsIndexesTableType>();
			if (!normals->reserveSafe(1))
			{
				return nullptr;
			}
			normals->emplace_back(ccNormalVectors::GetNormIndex(CCVector3(0, 0, 1)));
			mesh->setTriNormsTable(normals);
			if (!mesh->reservePerTriangleNormalIndexes())
			{
				return nullptr;
			}
			for (unsigned t = 0; t < kept; ++t)
			{
				mesh->addTriangleNormalIndexes(0, 0, 0);
			}
		}
		return mesh;
	}

	//! The available video memory (NVX_gpu_memory_info, KiB), or -1 when the driver does not give it
	long long AvailableVideoMemoryKiB(QOpenGLFunctions_2_1* gl)
	{
		const char* extensions = reinterpret_cast<const char*>(gl->glGetString(GL_EXTENSIONS));
		if (!extensions || !QByteArray(extensions).contains("GL_NVX_gpu_memory_info"))
		{
			return -1;
		}
		GLint kib = -1;
		gl->glGetIntegerv(0x9049 /*GL_GPU_MEMORY_INFO_CURRENT_AVAILABLE_VIDMEM_NVX*/, &kib);
		return kib;
	}

	//! Reads back 'elementCount' elements of 'elementBytes' bytes of the buffer bound to 'target', at 1025 samples and at the
	//! first element from byte 2^32 on, and compares each with 'expected(i, out)' (writes the bytes of the element i)
	/** A diagnostic of where the content of the GPU buffer stops being the data (measured, never asserted). **/
	template <class Expected>
	QString ReadBackLine(QOpenGLFunctions_2_1* gl, GLenum target, std::uint64_t elementCount, unsigned elementBytes, Expected expected)
	{
		std::vector<std::uint64_t> samples;
		for (std::uint64_t k = 0; k <= 1024; ++k)
		{
			samples.push_back(k * (elementCount - 1) / 1024);
		}
		samples.push_back((FourGiB + elementBytes - 1) / elementBytes);
		std::sort(samples.begin(), samples.end());

		std::vector<unsigned char> got(elementBytes);
		std::vector<unsigned char> want(elementBytes);
		unsigned                   matching   = 0;
		long long                  firstWrong = -1;
		long long                  lastRight  = -1;
		for (std::uint64_t i : samples)
		{
			if (i >= elementCount)
			{
				continue;
			}
			std::fill(got.begin(), got.end(), static_cast<unsigned char>(0xAB));
			gl->glGetBufferSubData(target, static_cast<GLintptr>(i * elementBytes), static_cast<GLsizeiptr>(elementBytes), got.data());
			expected(i, want.data());
			if (got == want)
			{
				++matching;
				lastRight = static_cast<long long>(i);
			}
			else if (firstWrong < 0)
			{
				firstWrong = static_cast<long long>(i);
			}
		}
		const GLenum error = gl->glGetError();
		return QString("readback: %1 of %2 samples match; first wrong element %3 (byte %4); last right element %5 (byte %6); GL error 0x%7")
		    .arg(matching)
		    .arg(samples.size())
		    .arg(firstWrong)
		    .arg(firstWrong < 0 ? -1 : firstWrong * static_cast<long long>(elementBytes))
		    .arg(lastRight)
		    .arg(lastRight < 0 ? -1 : lastRight * static_cast<long long>(elementBytes))
		    .arg(error, 0, 16);
	}

	//! Mesh case: the cached draw of a mesh whose one buffer of 'kind' is above 4 GiB
	struct MeshCase
	{
		unsigned         triangles;
		bool             expanded;
		ccMeshBufferKind kind;
	};

	// ---- raw probe ----

	//! The size of the probe framebuffer, and the pixels of the head and tail vertices
	constexpr int ProbeSize = 64;
	constexpr int HeadX     = 16;
	constexpr int TailX     = 48;
	constexpr int ProbeY    = 32;

	//! One draw of the probe: samples (one per point) and whether the head and tail pixels are lit
	struct ProbeResult
	{
		GLuint samples  = 0;
		bool   headLit  = false;
		bool   tailLit  = false;
		GLenum glError  = GL_NO_ERROR;

		QString text() const
		{
			return QString("samples %1, head pixel %2, tail pixel %3, GL error 0x%4")
			    .arg(samples)
			    .arg(headLit ? "lit" : "blank")
			    .arg(tailLit ? "lit" : "blank")
			    .arg(glError, 0, 16);
		}
	};

	//! The clip-space x of the center of the pixel column px
	float ClipX(int px)
	{
		return (px + 0.5f) / ProbeSize * 2.0f - 1.0f;
	}

	//! How the probe buffer is written: glBufferSubData in 64 MiB slices, or one write-only mapping (the route of ccGLBufferSlot::upload)
	enum class ProbeFill
	{
		Sliced,
		Mapped
	};

	//! How the probe draw reads the buffer: glVertexPointer (the octree cache), or a generic attribute and a program (cloud, mesh)
	enum class ProbePointer
	{
		FixedFunction,
		Generic
	};

	//! A GL_ARRAY_BUFFER of 'vertexCount' 16-byte vertices (x, y, z, w): the vertex v is at the tail pixel when
	//! v >= tailStart, else at the head pixel. The buffer is left bound.
	/** \return the buffer name, 0 when GL refuses it (why says the error) **/
	GLuint MakeProbeBuffer(QOpenGLFunctions_2_1* gl, ProbeFill fill, std::uint64_t vertexCount, std::uint64_t tailStart, QString& why)
	{
		while (gl->glGetError() != GL_NO_ERROR)
		{
		}
		GLuint buffer = 0;
		gl->glGenBuffers(1, &buffer);
		gl->glBindBuffer(GL_ARRAY_BUFFER, buffer);
		const std::uint64_t bytes = vertexCount * 16;
		gl->glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(bytes), nullptr, GL_STATIC_DRAW);
		GLenum error = gl->glGetError();
		if (error != GL_NO_ERROR)
		{
			why = QString("glBufferData of %1 bytes: GL error 0x%2").arg(bytes).arg(error, 0, 16);
			gl->glBindBuffer(GL_ARRAY_BUFFER, 0);
			gl->glDeleteBuffers(1, &buffer);
			return 0;
		}

		const float y       = (ProbeY + 0.5f) / ProbeSize * 2.0f - 1.0f;
		const float head[4] = {ClipX(HeadX), y, 0.0f, 1.0f};
		const float tail[4] = {ClipX(TailX), y, 0.0f, 1.0f};
		auto        write   = [&](std::uint64_t first, std::uint64_t count, float* dst)
		{
			for (std::uint64_t k = 0; k < count; ++k)
			{
				const float* src = (first + k >= tailStart) ? tail : head;
				std::copy(src, src + 4, dst + k * 4);
			}
		};

		bool written = true;
		if (fill == ProbeFill::Mapped)
		{
			float* mapped = static_cast<float*>(gl->glMapBuffer(GL_ARRAY_BUFFER, GL_WRITE_ONLY));
			if (!mapped)
			{
				why     = QString("glMapBuffer of %1 bytes failed").arg(bytes);
				written = false;
			}
			else
			{
				write(0, vertexCount, mapped);
				if (gl->glUnmapBuffer(GL_ARRAY_BUFFER) == GL_FALSE)
				{
					why     = QString("glUnmapBuffer of %1 bytes failed").arg(bytes);
					written = false;
				}
			}
		}
		else
		{
			constexpr std::uint64_t Chunk = 1u << 22; // vertices per upload (64 MiB)
			std::vector<float>      data(Chunk * 4);
			for (std::uint64_t start = 0; start < vertexCount; start += Chunk)
			{
				const std::uint64_t count = std::min(Chunk, vertexCount - start);
				write(start, count, data.data());
				gl->glBufferSubData(GL_ARRAY_BUFFER, static_cast<GLintptr>(start * 16), static_cast<GLsizeiptr>(count * 16), data.data());
			}
		}
		gl->glFinish();
		error = gl->glGetError();
		if (!written || error != GL_NO_ERROR)
		{
			why += QString(" upload of %1 bytes: GL error 0x%2").arg(bytes).arg(error, 0, 16);
			gl->glBindBuffer(GL_ARRAY_BUFFER, 0);
			gl->glDeleteBuffers(1, &buffer);
			return 0;
		}
		return buffer;
	}

	//! The program of the generic-attribute probe: the attribute 'pos' is the clip-space position, every fragment white
	constexpr GLuint ProbeAttribute = 1;
	std::unique_ptr<QOpenGLShaderProgram> MakeProbeProgram()
	{
		auto program = std::make_unique<QOpenGLShaderProgram>();
		if (!program->addShaderFromSourceCode(QOpenGLShader::Vertex, "#version 120\nattribute vec4 pos;\nvoid main() { gl_Position = pos; gl_PointSize = 1.0; }\n")
		    || !program->addShaderFromSourceCode(QOpenGLShader::Fragment, "#version 120\nvoid main() { gl_FragColor = vec4(1.0); }\n"))
		{
			return nullptr;
		}
		program->bindAttributeLocation("pos", ProbeAttribute);
		if (!program->link())
		{
			return nullptr;
		}
		return program;
	}

	//! Clears the probe framebuffer, points the vertex array at 'byteOffset' of the bound buffer, draws (first, count)
	/** 'program' is used (and its generic attribute) when not null, else glVertexPointer. **/
	ProbeResult DrawProbe(QOpenGLFunctions_2_1* gl, QOpenGLShaderProgram* program, std::uint64_t byteOffset, GLint first, GLsizei count)
	{
		ProbeResult result;
		gl->glClearColor(0, 0, 0, 1);
		gl->glClear(GL_COLOR_BUFFER_BIT);
		const void* offset = reinterpret_cast<const void*>(static_cast<std::uintptr_t>(byteOffset));
		if (program)
		{
			program->bind();
			gl->glEnableVertexAttribArray(ProbeAttribute);
			gl->glVertexAttribPointer(ProbeAttribute, 4, GL_FLOAT, GL_FALSE, 16, offset);
		}
		else
		{
			gl->glEnableClientState(GL_VERTEX_ARRAY);
			gl->glVertexPointer(4, GL_FLOAT, 16, offset);
		}

		GLuint query = 0;
		gl->glGenQueries(1, &query);
		gl->glBeginQuery(GL_SAMPLES_PASSED, query);
		gl->glDrawArrays(GL_POINTS, first, count);
		gl->glEndQuery(GL_SAMPLES_PASSED);
		gl->glGetQueryObjectuiv(query, GL_QUERY_RESULT, &result.samples);
		gl->glDeleteQueries(1, &query);
		if (program)
		{
			gl->glDisableVertexAttribArray(ProbeAttribute);
			program->release();
		}
		else
		{
			gl->glDisableClientState(GL_VERTEX_ARRAY);
		}

		unsigned char pixel[4] = {};
		gl->glReadPixels(HeadX, ProbeY, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
		result.headLit = pixel[0] > 128;
		gl->glReadPixels(TailX, ProbeY, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
		result.tailLit = pixel[0] > 128;
		result.glError = gl->glGetError();
		return result;
	}
} // namespace

Q_DECLARE_METATYPE(MeshCase)
Q_DECLARE_METATYPE(ProbeFill)
Q_DECLARE_METATYPE(ProbePointer)

class TestLargeBufferDraw : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void init();
	void cloudPositionsAbove4GiB();
	void meshAbove4GiB_data();
	void meshAbove4GiB();
	void octreeWireAbove4GiB();
	void rawVertexPointerAround4GiB_data();
	void rawVertexPointerAround4GiB();
	void splitSlotRebuildsMoreEntriesThanOneDrawCall();
};

void TestLargeBufferDraw::init()
{
	if (qgetenv("CC_TEST_LARGE_GL") != "1")
	{
		QSKIP("needs CC_TEST_LARGE_GL=1 (about 6 GiB of video memory and 10 GiB of RAM)");
	}
	// the buffers are above the default GPU memory budget (2 GiB, #71): these functions measure the buffers, not the budget
	ccGLProcessMemoryResidency().budget().setLimit(std::numeric_limits<std::uint64_t>::max());
}

//! Q1: the cached draw of a cloud whose position buffer is above 4 GiB (one glDrawArrays from first 0, ccGLDrawSplit)
void TestLargeBufferDraw::cloudPositionsAbove4GiB()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	qInfo("available video memory: %lld KiB", AvailableVideoMemoryKiB(h.gl()));
	ccGLCacheTestAccess::SetCloudCacheEnabled(true);

	// the reference: the full lattice, one point per cell
	std::unique_ptr<ccPointCloud> lattice = MakeColumnCloud(Columns * Rows, Columns * Rows);
	QVERIFY(lattice);
	const QImage reference = RenderInViewBox(h, *lattice);
	QVERIFY2(!reference.isNull(), "view rule or GL failed (reference)");
	QCOMPARE(lattice->lastDrawPath(), ccPointCloud::DrawPath::Cached);
	QVERIFY(GLTestHarness::DrawnFraction(reference) > 0.1);
	lattice.reset();

	// positive control: the lattice without its last columns differs from the reference (a cut tail is seen)
	std::unique_ptr<ccPointCloud> cut = MakeColumnCloud(Columns * Rows, (Columns - ControlDroppedColumns) * Rows);
	QVERIFY(cut);
	const QImage control = RenderInViewBox(h, *cut);
	QVERIFY2(!control.isNull(), "view rule or GL failed (control)");
	QVERIFY(DifferingPixels(control, reference) > 0);
	QVERIFY(DrawnColumns(control).second < DrawnColumns(reference).second);
	cut.reset();

	QElapsedTimer timer;
	timer.start();
	std::unique_ptr<ccPointCloud> large = MakeColumnCloud(CloudCount, CloudCount);
	QVERIFY2(large, "cannot allocate 380,000,000 points");
	qInfo("fill: %lld ms", static_cast<long long>(timer.restart()));

	const QImage image = RenderInViewBox(h, *large);
	qInfo("first draw (build and upload): %lld ms", static_cast<long long>(timer.elapsed()));
	QVERIFY2(!image.isNull(), "view rule or GL failed (large cloud)");
	// no room on the GPU: the draw is not from the cache, and the function fails here
	QCOMPARE(large->lastDrawPath(), ccPointCloud::DrawPath::Cached);
	const std::uint64_t bytes = large->glCache().byteCount();
	QVERIFY2(bytes > FourGiB, qPrintable(QString("byteCount %1").arg(bytes)));
	QCOMPARE(h.gl()->glGetError(), GLenum(GL_NO_ERROR));

	// diagnostic: the content of the GPU buffer (a cut upload and a cut draw look the same in the image)
	QVERIFY(large->glCache().bindForDraw(ccCloudBufferKind::Position));
	qInfo("cloud, %s",
	      qPrintable(ReadBackLine(h.gl(),
	                              GL_ARRAY_BUFFER,
	                              CloudCount,
	                              12,
	                              [](std::uint64_t i, unsigned char* out)
	                              {
		                              const float p[3] = {static_cast<float>(ColumnOf(i, CloudCount)), static_cast<float>(RowOf(i)), 0.0f};
		                              std::memcpy(out, p, sizeof(p));
	                              })));
	h.gl()->glBindBuffer(GL_ARRAY_BUFFER, 0);

	const QString line = CoverageLine(image, reference, bytes);
	qInfo("cloud, positions %llu bytes: %s", static_cast<unsigned long long>(bytes), qPrintable(line));
	QVERIFY2(DifferingPixels(image, reference) == 0, qPrintable(line));
}

void TestLargeBufferDraw::meshAbove4GiB_data()
{
	QTest::addColumn<MeshCase>("meshCase");
	QTest::newRow("indexed: TrianglesIndexed above 4 GiB") << MeshCase{IndexedTriangleCount, false, ccMeshBufferKind::TrianglesIndexed};
	QTest::newRow("expanded: ExpPosition above 4 GiB") << MeshCase{ExpandedTriangleCount, true, ccMeshBufferKind::ExpPosition};
}

//! Q2: the cached draw of a mesh whose one buffer is above 4 GiB
void TestLargeBufferDraw::meshAbove4GiB()
{
	QFETCH(MeshCase, meshCase);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	qInfo("available video memory: %lld KiB", AvailableVideoMemoryKiB(h.gl()));
	ccGLCacheTestAccess::SetMeshCacheEnabled(true);
	const Mode mode = meshCase.expanded ? Mode::TriNormals : Mode::NoColor;

	auto render = [&](ccMesh& mesh) -> QImage
	{
		if (!applyMode(mesh, h.context(), mode))
		{
			return {};
		}
		mesh.setName(QString()); // no PNG file
		return RenderInViewBox(h, mesh);
	};

	// the reference: the full lattice, one triangle per cell
	std::unique_ptr<ccMesh> lattice = MakeColumnMesh(Columns * Rows, Columns * Rows, meshCase.expanded);
	QVERIFY(lattice);
	const QImage reference = render(*lattice);
	QVERIFY2(!reference.isNull(), "view rule or GL failed (reference)");
	QCOMPARE(lattice->lastDrawPath(), ccGenericMesh::DrawPath::Cached);
	QVERIFY(GLTestHarness::DrawnFraction(reference) > 0.1);
	lattice.reset();

	// positive control: the lattice without its last columns differs from the reference
	std::unique_ptr<ccMesh> cut = MakeColumnMesh(Columns * Rows, (Columns - ControlDroppedColumns) * Rows, meshCase.expanded);
	QVERIFY(cut);
	const QImage control = render(*cut);
	QVERIFY2(!control.isNull(), "view rule or GL failed (control)");
	QVERIFY(DifferingPixels(control, reference) > 0);
	QVERIFY(DrawnColumns(control).second < DrawnColumns(reference).second);
	cut.reset();

	QElapsedTimer timer;
	timer.start();
	std::unique_ptr<ccMesh> large = MakeColumnMesh(meshCase.triangles, meshCase.triangles, meshCase.expanded);
	QVERIFY2(large, "cannot allocate the large mesh");
	qInfo("fill: %lld ms", static_cast<long long>(timer.restart()));

	const QImage image = render(*large);
	qInfo("first draw (build and upload): %lld ms", static_cast<long long>(timer.elapsed()));
	QVERIFY2(!image.isNull(), "view rule or GL failed (large mesh)");
	// no room on the GPU: the draw is not from the cache, and the function fails here
	QCOMPARE(large->lastDrawPath(), ccGenericMesh::DrawPath::Cached);

	std::uint64_t bytes = 0;
	if (meshCase.expanded)
	{
		ccMeshVertexCache* vertexCache = large->vertexCacheForDraw();
		QVERIFY(vertexCache);
		bytes = vertexCache->slot(meshCase.kind).byteCount();
	}
	else
	{
		bytes = large->indexCache().slot(meshCase.kind).byteCount();
	}
	QVERIFY2(bytes > FourGiB, qPrintable(QString("byteCount %1").arg(bytes)));
	QCOMPARE(h.gl()->glGetError(), GLenum(GL_NO_ERROR));

	// diagnostic: the content of the GPU buffer (a cut upload and a cut draw look the same in the image)
	const unsigned n = meshCase.triangles;
	if (meshCase.expanded)
	{
		QVERIFY(large->vertexCacheForDraw()->slot(meshCase.kind).bind());
		qInfo("mesh, %s, %s",
		      QTest::currentDataTag(),
		      qPrintable(ReadBackLine(h.gl(),
		                              GL_ARRAY_BUFFER,
		                              n,
		                              36,
		                              [n](std::uint64_t t, unsigned char* out)
		                              {
			                              const float c = static_cast<float>(ColumnOf(t, n));
			                              const float r = static_cast<float>(RowOf(t));
			                              const float p[9] = {c, r, 0, c + 1, r, 0, c + 1, r + 1, 0};
			                              std::memcpy(out, p, sizeof(p));
		                              })));
		h.gl()->glBindBuffer(GL_ARRAY_BUFFER, 0);
	}
	else
	{
		QVERIFY(large->indexCache().slot(meshCase.kind).bind());
		qInfo("mesh, %s, %s",
		      QTest::currentDataTag(),
		      qPrintable(ReadBackLine(h.gl(),
		                              GL_ELEMENT_ARRAY_BUFFER,
		                              n,
		                              12,
		                              [n](std::uint64_t t, unsigned char* out)
		                              {
			                              const unsigned c = ColumnOf(t, n);
			                              const unsigned r = RowOf(t);
			                              const unsigned v[3] = {Corner(c, r), Corner(c + 1, r), Corner(c + 1, r + 1)};
			                              std::memcpy(out, v, sizeof(v));
		                              })));
		h.gl()->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	}

	const QString line = CoverageLine(image, reference, bytes);
	qInfo("mesh, %s, %llu bytes: %s", QTest::currentDataTag(), static_cast<unsigned long long>(bytes), qPrintable(line));
	QVERIFY2(DifferingPixels(image, reference) == 0, qPrintable(line));
}

//! Q4: the cached WIRE draw of an octree whose WireLines buffer is above 4 GiB (one glDrawArrays, glVertexPointer)
/** The cells are in the order of their Morton codes: the first cells of the buffer are those of the low corner of the box.
    The reference is the old path (glBegin) of the same cloud. The positive control: the old path of the cloud of the
    first octant only (the cells of the first 12.5% of the buffer) differs from it.
**/
void TestLargeBufferDraw::octreeWireAbove4GiB()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	qInfo("available video memory: %lld KiB", AvailableVideoMemoryKiB(h.gl()));

	QElapsedTimer timer;
	timer.start();
	std::unique_ptr<ccPointCloud> large = MakeLatticeCloud([](unsigned, unsigned, unsigned) { return true; });
	QVERIFY2(large, "cannot allocate 16,777,216 points");
	qInfo("fill: %lld ms", static_cast<long long>(timer.restart()));

	// the reference: the old path of the same cloud
	ccOctree::DrawPath path  = ccOctree::DrawPath::None;
	unsigned           cells = 0;
	const QImage       reference = DrawWireOctree(h, *large, false, path, cells);
	qInfo("old-path draw: %lld ms", static_cast<long long>(timer.restart()));
	QVERIFY2(!reference.isNull(), "the octree or the view rule failed (reference)");
	QCOMPARE(path, ccOctree::DrawPath::OldPath);
	QCOMPARE(cells, OctreeSide * OctreeSide * OctreeSide); // one point per cell
	QVERIFY(GLTestHarness::DrawnFraction(reference) > 0.0);
	const std::uint64_t bytes = static_cast<std::uint64_t>(cells) * WireBytesPerCell;
	QVERIFY2(bytes > FourGiB, qPrintable(QString("WireLines bytes %1").arg(bytes)));

	// positive control: the first octant only (and the far corner, so the box is the same) differs from the reference
	{
		const unsigned                half = OctreeSide / 2;
		std::unique_ptr<ccPointCloud> cut  = MakeLatticeCloud([half](unsigned x, unsigned y, unsigned z) { return x < half && y < half && z < half; });
		QVERIFY(cut);
		ccOctree::DrawPath cutPath  = ccOctree::DrawPath::None;
		unsigned           cutCells = 0;
		const QImage       control  = DrawWireOctree(h, *cut, false, cutPath, cutCells);
		QVERIFY2(!control.isNull(), "the octree or the view rule failed (control)");
		QCOMPARE(cutPath, ccOctree::DrawPath::OldPath);
		qInfo("control (first octant): %u cells, differing pixels %d, lit pixels %d of %d", cutCells, DifferingPixels(control, reference), LitPixels(control), LitPixels(reference));
		QVERIFY(DifferingPixels(control, reference) > 0);
	}
	timer.restart();

	const QImage image = DrawWireOctree(h, *large, true, path, cells);
	qInfo("first cached draw (build and upload): %lld ms", static_cast<long long>(timer.elapsed()));
	QVERIFY2(!image.isNull(), "the octree or the view rule failed (cached)");
	// no room on the GPU: the draw is not from the cache, and the function fails here
	QCOMPARE(path, ccOctree::DrawPath::Cached);
	QCOMPARE(h.gl()->glGetError(), GLenum(GL_NO_ERROR));

	const QString line = QString("octree WIRE, WireLines %1 bytes (2^32 at %2%, bytes mod 2^32 = %3%): differing pixels %4; lit pixels %5 of the reference's %6")
	                         .arg(bytes)
	                         .arg(100.0 * static_cast<double>(FourGiB) / static_cast<double>(bytes), 0, 'f', 1)
	                         .arg(100.0 * static_cast<double>(bytes % FourGiB) / static_cast<double>(bytes), 0, 'f', 1)
	                         .arg(DifferingPixels(image, reference))
	                         .arg(LitPixels(image))
	                         .arg(LitPixels(reference));
	qInfo("%s", qPrintable(line));
	QVERIFY2(DifferingPixels(image, reference) == 0, qPrintable(line));
}

void TestLargeBufferDraw::rawVertexPointerAround4GiB_data()
{
	QTest::addColumn<ProbeFill>("fill");
	QTest::addColumn<ProbePointer>("pointer");
	QTest::newRow("sliced fill, glVertexPointer") << ProbeFill::Sliced << ProbePointer::FixedFunction;
	QTest::newRow("mapped fill, glVertexPointer") << ProbeFill::Mapped << ProbePointer::FixedFunction;
	QTest::newRow("sliced fill, generic attribute") << ProbeFill::Sliced << ProbePointer::Generic;
	QTest::newRow("mapped fill, generic attribute") << ProbeFill::Mapped << ProbePointer::Generic;
}

//! Q3: one buffer drawn with glDrawArrays: exactly 2^32 bytes, and above (with a moved pointer, a moved first)
/** Asserted: the buffer of exactly 2^32 bytes draws every vertex (why SlicedOnlyWriteBytes is 2^32, not above it);
    on the mapped rows that failure is expected (the driver).
    Measured only (qInfo lines, no assertion): the draws of the buffer of 2^32 + 16 MiB (B to G).
    The positive control (one vertex less: the tail pixel blank) is asserted on the sliced rows.
    The rows: the two write routes and the two pointer kinds.
**/
void TestLargeBufferDraw::rawVertexPointerAround4GiB()
{
	QFETCH(ProbeFill, fill);
	QFETCH(ProbePointer, pointer);
	const char* tag = QTest::currentDataTag();

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	QOpenGLFunctions_2_1* gl = h.gl();
	qInfo("available video memory: %lld KiB", AvailableVideoMemoryKiB(gl));

	std::unique_ptr<QOpenGLShaderProgram> program;
	if (pointer == ProbePointer::Generic)
	{
		program = MakeProbeProgram();
		QVERIFY2(program, "the probe program does not build");
	}

	QOpenGLFramebufferObjectFormat format;
	format.setAttachment(QOpenGLFramebufferObject::NoAttachment);
	format.setInternalTextureFormat(GL_RGBA8);
	QOpenGLFramebufferObject fbo(ProbeSize, ProbeSize, format);
	QVERIFY(fbo.isValid());
	QVERIFY(fbo.bind());
	gl->glViewport(0, 0, ProbeSize, ProbeSize);
	gl->glUseProgram(0);
	gl->glMatrixMode(GL_PROJECTION);
	gl->glLoadIdentity();
	gl->glMatrixMode(GL_MODELVIEW);
	gl->glLoadIdentity();
	gl->glDisable(GL_DEPTH_TEST);
	gl->glDisable(GL_LIGHTING);
	gl->glDisable(GL_BLEND);
	gl->glDisable(GL_TEXTURE_2D);
	gl->glDisable(GL_POINT_SMOOTH);
	gl->glDisable(GL_VERTEX_PROGRAM_POINT_SIZE);
	gl->glPointSize(1.0f);
	gl->glColor4f(1, 1, 1, 1);

	constexpr std::uint64_t ExactVertices = FourGiB / 16; // 2^28 vertices: 2^32 bytes
	constexpr std::uint64_t ExtraVertices = 1u << 20;     // 16 MiB past 2^32
	constexpr std::uint64_t AboveVertices = ExactVertices + ExtraVertices;
	QOpenGLShaderProgram*   p             = program.get();

	ProbeResult exactControl;
	ProbeResult exactAll;

	// A: exactly 2^32 bytes; only the last vertex (bytes 2^32 - 16 to 2^32) is at the tail pixel
	{
		QString      why;
		const GLuint buffer = MakeProbeBuffer(gl, fill, ExactVertices, ExactVertices - 1, why);
		QVERIFY2(buffer != 0, qPrintable("no room for the 2^32-byte buffer: " + why));

		// positive control: without the last vertex, the tail pixel is blank and one sample is missing
		const ProbeResult control = DrawProbe(gl, p, 0, 0, static_cast<GLsizei>(ExactVertices - 1));
		qInfo("%s: A control, 2^32 bytes, draw (0, 2^28 - 1): %s", tag, qPrintable(control.text()));

		const ProbeResult all = DrawProbe(gl, p, 0, 0, static_cast<GLsizei>(ExactVertices));
		qInfo("%s: A, 2^32 bytes, one draw (0, 2^28) from offset 0: %s", tag, qPrintable(all.text()));

		gl->glBindBuffer(GL_ARRAY_BUFFER, 0);
		gl->glDeleteBuffers(1, &buffer);

		// the control proves the observer on the sliced rows (their data reaches the GPU); the assertions wait for B to G
		exactControl = control;
		exactAll     = all;
	}

	// B, C, D, E: 2^32 + 16 MiB; the vertices from byte 2^32 on are at the tail pixel (measured, not asserted)
	{
		QString      why;
		const GLuint buffer = MakeProbeBuffer(gl, fill, AboveVertices, ExactVertices, why);
		QVERIFY2(buffer != 0, qPrintable("no room for the (2^32 + 16 MiB)-byte buffer: " + why));

		const ProbeResult b = DrawProbe(gl, p, 0, 0, static_cast<GLsizei>(AboveVertices));
		qInfo("%s: B, 2^32 + 16 MiB, one draw (0, 2^28 + 2^20) from offset 0: %s (all drawn: samples %llu, both lit)",
		      tag,
		      qPrintable(b.text()),
		      static_cast<unsigned long long>(AboveVertices));

		const ProbeResult c = DrawProbe(gl, p, FourGiB, 0, static_cast<GLsizei>(ExtraVertices));
		qInfo("%s: C, pointer moved to byte 2^32, draw (0, 2^20): %s (all drawn: samples %llu, tail lit, head blank)",
		      tag,
		      qPrintable(c.text()),
		      static_cast<unsigned long long>(ExtraVertices));

		const ProbeResult d = DrawProbe(gl, p, 0, static_cast<GLint>(ExactVertices), static_cast<GLsizei>(ExtraVertices));
		qInfo("%s: D, offset 0, first 2^28 (byte 2^32), draw 2^20: %s (all drawn: samples %llu, tail lit, head blank)",
		      tag,
		      qPrintable(d.text()),
		      static_cast<unsigned long long>(ExtraVertices));

		const ProbeResult e = DrawProbe(gl, p, (ExactVertices - ExtraVertices / 2) * 16, 0, static_cast<GLsizei>(ExtraVertices));
		qInfo("%s: E, pointer moved to byte 2^32 - 8 MiB, draw (0, 2^20) across 2^32: %s (all drawn: samples %llu, both lit)",
		      tag,
		      qPrintable(e.text()),
		      static_cast<unsigned long long>(ExtraVertices));

		// where the data on the GPU stops: the first 16 MiB (byte count mod 2^32), and 16 MiB from byte 256 MiB
		const ProbeResult f = DrawProbe(gl, p, 0, 0, static_cast<GLsizei>(ExtraVertices));
		qInfo("%s: F, offset 0, draw (0, 2^20) (bytes 0 to 16 MiB): %s (all drawn: samples %llu, head lit, tail blank)",
		      tag,
		      qPrintable(f.text()),
		      static_cast<unsigned long long>(ExtraVertices));

		const ProbeResult g = DrawProbe(gl, p, 0, static_cast<GLint>(1u << 24), static_cast<GLsizei>(ExtraVertices));
		qInfo("%s: G, offset 0, first 2^24 (byte 256 MiB), draw 2^20: %s (all drawn: samples %llu, head lit, tail blank)",
		      tag,
		      qPrintable(g.text()),
		      static_cast<unsigned long long>(ExtraVertices));

		gl->glBindBuffer(GL_ARRAY_BUFFER, 0);
		gl->glDeleteBuffers(1, &buffer);
	}

	fbo.release();
	program.reset();

	if (fill == ProbeFill::Sliced)
	{
		QVERIFY2(!exactControl.tailLit && exactControl.headLit && exactControl.samples == ExactVertices - 1, qPrintable(exactControl.text()));
	}
	else
	{
		// measured 2026-12-15 (RTX 4090, driver 610.88): one mapping of exactly 2^32 bytes gets no byte onto the GPU
		QEXPECT_FAIL("", "driver: a write-only mapping of 2^32 bytes or more keeps only (size mod 2^32) bytes; upload() and rebuild() write such buffers in slices (#305)", Continue);
	}
	QVERIFY2(exactAll.tailLit && exactAll.headLit && exactAll.samples == ExactVertices && exactAll.glError == GL_NO_ERROR,
	         qPrintable(exactAll.text()));
}

//! rebuild() of a split slot with more entries than one draw call takes (MaxEntryCount + 1 = 2^31 entries of 1 byte: 2 GiB)
/** rebuild() takes no byte count: it is entries x the bytes of one entry of the fill, so the entry count needs a real
    buffer. The smallest entry (one byte) keeps it at 2 GiB, below 2^32: the mapped route.
    Positive control: the slot of one draw call refuses the same rebuild, before any allocation.
**/
void TestLargeBufferDraw::splitSlotRebuildsMoreEntriesThanOneDrawCall()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	qInfo("available video memory: %lld KiB", AvailableVideoMemoryKiB(h.gl()));

	using ByteUnit                 = ccGLUnit<unsigned char, 1>;
	const std::size_t            above  = ccGLBufferSlot::MaxEntryCount + 1;
	const ccGLBufferSlot::Stamps stamps{11, 0, 0, 0};
	// byte i holds i mod 251 (a prime: a misplaced range shows)
	const auto byteOf = [](std::size_t i) { return static_cast<unsigned char>(i % 251); };

	std::size_t   written = 0;
	std::size_t   end     = 0;
	ccGLRangeFill fill    = ccGLRangeFill::Of<ByteUnit>(
        [&](ByteUnit* dst, std::size_t first, std::size_t count)
        {
            for (std::size_t j = 0; j < count; ++j)
            {
                dst[j].values[0] = byteOf(first + j);
            }
            written += count;
            end = (std::max)(end, first + count);
        });

	// positive control: the slot of one draw call refuses it, and the fill is not called
	{
		StoresOfTests::SlotOfTests<ccGLBufferSlot> oneCallStore;
		QCOMPARE(oneCallStore.slot.rebuild(h.gl(), QOpenGLBuffer::VertexBuffer, GL_STATIC_DRAW, above, stamps, fill), ccGLBufferSlot::Result::AllocationFailed);
		QCOMPARE(written, std::size_t(0));
	}

	StoresOfTests::SlotOfTests<ccGLSplitDrawBufferSlot> splitStore;
	ccGLSplitDrawBufferSlot&                            slot = splitStore.slot;
	// opted in, a lack of video memory fails here (AllocationFailed), it never skips
	QCOMPARE(slot.rebuild(h.gl(), QOpenGLBuffer::VertexBuffer, GL_STATIC_DRAW, above, stamps, fill), ccGLBufferSlot::Result::Ok);
	QCOMPARE(written, above);
	QCOMPARE(end, above);
	QCOMPARE(slot.entryCount(), above);
	QCOMPARE(slot.byteCount(), above); // 1 byte per entry
	QVERIFY(slot.isFresh(stamps, above));
	QCOMPARE(h.arrayBufferBinding(), 0);

	// the first and the last bytes of the buffer, read back
	QVERIFY(slot.bind());
	GLint storeBytes = 0;
	h.gl()->glGetBufferParameteriv(GL_ARRAY_BUFFER, GL_BUFFER_SIZE, &storeBytes);
	unsigned char head[256]{};
	unsigned char tail[256]{};
	h.gl()->glGetBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(head), head);
	h.gl()->glGetBufferSubData(GL_ARRAY_BUFFER, static_cast<GLintptr>(above - sizeof(tail)), sizeof(tail), tail);
	h.gl()->glBindBuffer(GL_ARRAY_BUFFER, 0);
	QCOMPARE(h.gl()->glGetError(), static_cast<GLenum>(GL_NO_ERROR));
	QCOMPARE(static_cast<std::uint64_t>(static_cast<std::uint32_t>(storeBytes)), static_cast<std::uint64_t>(above)); // 2^31 wraps GLint
	for (std::size_t i = 0; i < sizeof(head); ++i)
	{
		QCOMPARE(head[i], byteOf(i));
		QCOMPARE(tail[i], byteOf(above - sizeof(tail) + i));
	}
}

QTEST_MAIN(TestLargeBufferDraw)
#include "TestLargeBufferDraw.moc"
