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

//! Load-time benchmark of the OBJ filter (#188): disk read, parse and mesh building
/** Use: BenchObjLoad <file.obj> <megabytes> <runs> [<parse threads>]
    If <file.obj> does not exist, the program first writes it: a textured grid mesh of about <megabytes> MB
    (Blender layout: 'mtllib', 'o', then every 'v', every 'vt', every 'vn', then 'usemtl' and the faces 'f v/vt/vn' x 3),
    and the MTL file beside it. An existing file is used as it is (the same file for a before / after comparison).
    It prints eight lines on stdout:
      file bytes=<n> generated=<0|1>
      read runs=<n> ms=<median> MBps=<rate>
      scan_qt runs=<n> ms=<median>
      scan_bytes runs=<n> ms=<median>
      load_1thread runs=<n> ms=<median>
      load runs=<n> ms=<median> result=<code> points=<n> triangles=<n>
      parse threads=<n> blocks=<n> blocks_parsed_again=<n>
      build ms=<load_1thread median - scan_bytes median>
    'read' reads the bytes of the file from disk in 64 MB blocks (no parsing).
    'scan_qt' parses every line as the QString reader of BASE f343f8f3 did (QTextStream::readLine, simplified, split,
    toDouble / toFloat / toInt), and 'scan_bytes' with the parser of the loader on one thread (ccUtf8LineStream,
    ObjLine): read and parse, no mesh is built.
    'load' is ObjFilter::loadFile with no parent widget (no progress dialog) and no global shift dialog. The loader
    parses the text in blocks on worker threads: 'parse' tells how many threads it started (<parse threads> if
    given, otherwise the loader's own choice), the number of blocks, and the blocks parsed twice (a line continued
    with '\' over the end of a block).
    'load_1thread' is the same load with no worker thread (the calling thread parses the blocks).
    'build' is an estimate of the rest of the load (the mesh, its tables, the normals compression): the time of the
    load on one thread minus the time of the parse on one thread.
    Each run is printed on stderr. 'ms' is the median (nearest rank) of the runs.
    The page cache of the system holds the file after the first run: the read times are those of a cached file.
**/

// qCoreIO
#include <ObjFilter.h>
#include <ObjLine.h>

// qCC_db
#include <ccDurationSummary.h>
#include <ccHObject.h>
#include <ccMesh.h>
#include <ccPointCloud.h>
#include <ccUtf8File.h>
#include <ccUtf8Text.h>

// qCC_io
#include <FileIOFilter.h>

// Qt
#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QStringList>
#include <QTextStream>

// System
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string_view>
#include <vector>

namespace
{
	//! Appends text to a block that is flushed to a file when it is full
	class BlockWriter
	{
	  public:
		explicit BlockWriter(QFile& file)
		    : m_file(file)
		{
			m_block.reserve(BlockSize + 256);
		}
		~BlockWriter()
		{
			flush();
		}

		void text(const char* s)
		{
			m_block.insert(m_block.end(), s, s + std::strlen(s));
		}
		void fixed(double value, int decimals)
		{
			char buffer[64];
			auto r = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::fixed, decimals);
			m_block.insert(m_block.end(), buffer, r.ptr);
		}
		void integer(unsigned long long value)
		{
			char buffer[32];
			auto r = std::to_chars(buffer, buffer + sizeof(buffer), value);
			m_block.insert(m_block.end(), buffer, r.ptr);
		}
		void endLine()
		{
			m_block.push_back('\n');
			if (m_block.size() >= BlockSize)
			{
				flush();
			}
		}
		bool ok() const
		{
			return m_ok;
		}
		void flush()
		{
			if (!m_block.empty())
			{
				m_ok = m_ok && (m_file.write(m_block.data(), static_cast<qint64>(m_block.size())) == static_cast<qint64>(m_block.size()));
				m_block.clear();
			}
		}

	  private:
		static constexpr size_t BlockSize = 16u << 20;
		QFile&                  m_file;
		std::vector<char>       m_block;
		bool                    m_ok = true;
	};

	//! Writes a textured grid mesh of about 'megabytes' MB (and its MTL file)
	bool Generate(const QString& filename, unsigned long megabytes)
	{
		// about 235 bytes per grid vertex: v (~35), vt (~20), vn (~30), 2 faces (~150 with 7-digit indexes)
		const double        targetBytes = static_cast<double>(megabytes) * 1024.0 * 1024.0;
		const unsigned long side        = std::max(2ul, static_cast<unsigned long>(std::sqrt(targetBytes / 235.0)));

		const QString mtlName = QFileInfo(filename).completeBaseName() + ".mtl";
		{
			QFile mtl(QFileInfo(filename).absolutePath() + "/" + mtlName);
			if (!mtl.open(QFile::WriteOnly))
			{
				return false;
			}
			mtl.write("newmtl bench_material\nKa 1 1 1\nKd 0.8 0.8 0.8\nKs 0 0 0\n");
		}

		QFile file(filename);
		if (!file.open(QFile::WriteOnly))
		{
			return false;
		}
		BlockWriter w(file);
		w.text("# BenchObjLoad grid ");
		w.integer(side);
		w.text(" x ");
		w.integer(side);
		w.endLine();
		w.text("mtllib ");
		w.text(mtlName.toUtf8().constData());
		w.endLine();
		w.text("o bench");
		w.endLine();

		auto height = [](double x, double y)
		{
			return 0.5 * std::sin(x * 0.37) * std::cos(y * 0.23);
		};
		for (unsigned long j = 0; j < side; ++j)
		{
			for (unsigned long i = 0; i < side; ++i)
			{
				const double x = i * 0.01;
				const double y = j * 0.01;
				w.text("v ");
				w.fixed(x, 6);
				w.text(" ");
				w.fixed(height(x, y), 6);
				w.text(" ");
				w.fixed(-y, 6);
				w.endLine();
			}
		}
		for (unsigned long j = 0; j < side; ++j)
		{
			for (unsigned long i = 0; i < side; ++i)
			{
				w.text("vt ");
				w.fixed(static_cast<double>(i) / (side - 1), 6);
				w.text(" ");
				w.fixed(static_cast<double>(j) / (side - 1), 6);
				w.endLine();
			}
		}
		for (unsigned long j = 0; j < side; ++j)
		{
			for (unsigned long i = 0; i < side; ++i)
			{
				// normal of the height field (finite differences)
				const double x  = i * 0.01;
				const double y  = j * 0.01;
				const double dx = (height(x + 0.001, y) - height(x - 0.001, y)) / 0.002;
				const double dy = (height(x, y + 0.001) - height(x, y - 0.001)) / 0.002;
				const double n  = std::sqrt(dx * dx + 1.0 + dy * dy);
				w.text("vn ");
				w.fixed(-dx / n, 4);
				w.text(" ");
				w.fixed(1.0 / n, 4);
				w.text(" ");
				w.fixed(dy / n, 4);
				w.endLine();
			}
		}
		w.text("usemtl bench_material");
		w.endLine();
		auto corner = [&w](unsigned long k)
		{
			w.text(" ");
			w.integer(k);
			w.text("/");
			w.integer(k);
			w.text("/");
			w.integer(k);
		};
		for (unsigned long j = 0; j + 1 < side; ++j)
		{
			for (unsigned long i = 0; i + 1 < side; ++i)
			{
				const unsigned long k = j * side + i + 1; // OBJ indexes start at 1
				w.text("f");
				corner(k);
				corner(k + 1);
				corner(k + side);
				w.endLine();
				w.text("f");
				corner(k + 1);
				corner(k + side + 1);
				corner(k + side);
				w.endLine();
			}
		}
		w.flush();
		return w.ok();
	}

	//! Reads every byte of the file (no parsing); returns false on a read error
	bool ReadOnly(const QString& filename, unsigned long long& checksum)
	{
		QFile file(filename);
		if (!file.open(QFile::ReadOnly))
		{
			return false;
		}
		std::vector<char> block(64u << 20);
		for (;;)
		{
			const qint64 n = file.read(block.data(), static_cast<qint64>(block.size()));
			if (n < 0)
			{
				return false;
			}
			if (n == 0)
			{
				return true;
			}
			// one byte per 4 KB page: the compiler cannot drop the read
			for (qint64 i = 0; i < n; i += 4096)
			{
				checksum += static_cast<unsigned char>(block[static_cast<size_t>(i)]);
			}
		}
	}

	//! Parse only, as the QString reader of BASE f343f8f3 did it: QTextStream::readLine, simplified, split, toDouble...
	/** A measurement replica (no mesh is built): the cost of the old way of reading the numbers.
	**/
	double ScanQt(const QString& filename)
	{
		QFile file(filename);
		if (!file.open(QFile::ReadOnly))
		{
			return 0.0;
		}
		QTextStream stream(&file);
		double      sum = 0.0;
		for (QString line = stream.readLine(); !line.isNull(); line = stream.readLine())
		{
			const QStringList tokens = line.simplified().split(QChar(' '), Qt::SkipEmptyParts);
			if (tokens.size() < 2)
			{
				continue;
			}
			if (tokens.front() == "v" || tokens.front() == "vn")
			{
				for (int i = 1; i < tokens.size() && i < 4; ++i)
				{
					sum += tokens[i].toDouble();
				}
			}
			else if (tokens.front() == "vt")
			{
				sum += tokens[1].toFloat();
			}
			else if (tokens.front().startsWith('f'))
			{
				for (int i = 1; i < tokens.size(); ++i)
				{
					for (const QString& part : tokens[i].split('/'))
					{
						sum += part.toInt();
					}
				}
			}
		}
		return sum;
	}

	//! Parse only, as the loader does it (#188): ccUtf8LineStream, ObjLine (no mesh is built)
	double ScanBytes(const QString& filename)
	{
		QFile file(filename);
		if (!file.open(QFile::ReadOnly))
		{
			return 0.0;
		}
		ccUtf8LineStream       reader(file);
		ObjLine                line;
		double                 sum = 0.0;
		std::string_view       l;
		while (reader.next(l))
		{
			line.parse(l);
			sum += line.value(0) + line.value(1) + line.value(2) + line.uv(0);
			for (const ObjCorner& c : line.corners())
			{
				sum += c.v + c.vt + c.vn;
			}
		}
		return sum;
	}

	//! Median time of 'runs' calls of 'scan' (ms); each run on stderr
	template <typename Scan>
	ccDurationSummary TimeRuns(const char* name, unsigned long runs, Scan scan)
	{
		std::vector<std::int64_t> ms;
		for (unsigned long r = 0; r < runs; ++r)
		{
			QElapsedTimer t;
			t.start();
			const double sum = scan();
			ms.push_back(t.elapsed());
			std::fprintf(stderr, "BenchObjLoad: %s run %lu ms=%lld (sum %g)\n", name, r + 1, static_cast<long long>(ms.back()), sum);
		}
		return ccDurationSummary::Of(ms);
	}

	bool ParseUnsigned(const char* s, unsigned long& value)
	{
		char* end = nullptr;
		value     = std::strtoul(s, &end, 10);
		return end && *end == '\0' && end != s;
	}
} // namespace

int main(int argc, char** argv)
{
	QApplication app(argc, argv);

	unsigned long megabytes   = 0;
	unsigned long runs        = 0;
	unsigned long threadsArg  = 0;
	const bool    threadsGiven = (argc == 5);
	if ((argc != 4 && argc != 5) || !ParseUnsigned(argv[2], megabytes) || !ParseUnsigned(argv[3], runs) || megabytes == 0 || runs == 0
	    || (threadsGiven && (!ParseUnsigned(argv[4], threadsArg) || threadsArg > 1024)))
	{
		std::fprintf(stderr, "Use: BenchObjLoad <file.obj> <megabytes> <runs> [<parse threads>]   (megabytes >= 1, runs >= 1; an existing file is used as it is; parse threads: 0 to 1024, default: the loader's choice)\n");
		return 2;
	}
	const int parseThreads = threadsGiven ? static_cast<int>(threadsArg) : -1;
	const QString filename = QString::fromLocal8Bit(argv[1]);

	bool generated = false;
	if (!QFileInfo::exists(filename))
	{
		QElapsedTimer t;
		t.start();
		if (!Generate(filename, megabytes))
		{
			std::fprintf(stderr, "BenchObjLoad: failed to write '%s'\n", argv[1]);
			return 1;
		}
		generated = true;
		std::fprintf(stderr, "BenchObjLoad: generated in %lld ms\n", static_cast<long long>(t.elapsed()));
	}
	const qint64 bytes = QFileInfo(filename).size();
	std::printf("file bytes=%lld generated=%d\n", static_cast<long long>(bytes), generated ? 1 : 0);
	std::fflush(stdout);

	std::vector<std::int64_t> readMs;
	for (unsigned long r = 0; r < runs; ++r)
	{
		unsigned long long checksum = 0;
		QElapsedTimer      t;
		t.start();
		if (!ReadOnly(filename, checksum))
		{
			std::fprintf(stderr, "BenchObjLoad: failed to read '%s'\n", argv[1]);
			return 1;
		}
		readMs.push_back(t.elapsed());
		std::fprintf(stderr, "BenchObjLoad: read run %lu ms=%lld (checksum %llu)\n", r + 1, static_cast<long long>(readMs.back()), checksum);
	}
	const ccDurationSummary read = ccDurationSummary::Of(readMs);
	std::printf("read runs=%zu ms=%lld MBps=%.1f\n", read.count(), static_cast<long long>(read.median()),
	            read.median() > 0 ? (bytes / 1048576.0) / (read.median() / 1000.0) : 0.0);
	std::fflush(stdout);

	const ccDurationSummary scanQt = TimeRuns("scan_qt", runs, [&filename]()
	                                          { return ScanQt(filename); });
	std::printf("scan_qt runs=%zu ms=%lld\n", scanQt.count(), static_cast<long long>(scanQt.median()));
	const ccDurationSummary scanBytes = TimeRuns("scan_bytes", runs, [&filename]()
	                                             { return ScanBytes(filename); });
	std::printf("scan_bytes runs=%zu ms=%lld\n", scanBytes.count(), static_cast<long long>(scanBytes.median()));
	std::fflush(stdout);

	int                  result    = 0;
	unsigned             points    = 0;
	unsigned             triangles = 0;
	ObjFilter::ReadStats stats;
	// the median time of 'runs' loads with 'threads' parse threads (negative: the loader's own choice)
	auto timeLoads = [&](const char* name, int threads)
	{
		std::vector<std::int64_t> loadMs;
		for (unsigned long r = 0; r < runs; ++r)
		{
			ObjFilter             filter;
			ObjFilter::ReadTuning tuning;
			tuning.parseThreads = threads;
			filter.setReadTuning(tuning);
			ccHObject                    container;
			FileIOFilter::LoadParameters params;
			CCVector3d                   shift(0, 0, 0);
			bool                         shiftEnabled = false;
			params.alwaysDisplayLoadDialog            = false;
			params.shiftHandlingMode                  = ccGlobalShiftManager::Mode::NO_DIALOG;
			params._coordinatesShiftEnabled           = &shiftEnabled;
			params._coordinatesShift                  = &shift;
			params.parentWidget                       = nullptr;

			QElapsedTimer t;
			t.start();
			result = static_cast<int>(filter.loadFile(filename, container, params));
			loadMs.push_back(t.elapsed());
			stats = filter.lastReadStats();

			ccHObject::Container meshes;
			container.filterChildren(meshes, true, CC_TYPES::MESH, true);
			ccHObject::Container clouds;
			container.filterChildren(clouds, true, CC_TYPES::POINT_CLOUD, true);
			triangles = meshes.empty() ? 0 : static_cast<ccMesh*>(meshes.front())->size();
			points    = clouds.empty() ? 0 : static_cast<ccPointCloud*>(clouds.front())->size();
			std::fprintf(stderr, "BenchObjLoad: %s run %lu ms=%lld\n", name, r + 1, static_cast<long long>(loadMs.back()));
		}
		return ccDurationSummary::Of(loadMs);
	};

	const ccDurationSummary loadOneThread = timeLoads("load_1thread", 0);
	std::printf("load_1thread runs=%zu ms=%lld\n", loadOneThread.count(), static_cast<long long>(loadOneThread.median()));
	std::fflush(stdout);
	const ccDurationSummary load = timeLoads("load", parseThreads);
	std::printf("load runs=%zu ms=%lld result=%d points=%u triangles=%u\n", load.count(), static_cast<long long>(load.median()), result, points, triangles);
	std::printf("parse threads=%u blocks=%u blocks_parsed_again=%u\n", stats.parseThreads, stats.blocks, stats.blocksParsedAgain);
	std::printf("build ms=%lld\n", static_cast<long long>(loadOneThread.median() - scanBytes.median()));
	return result == 0 ? 0 : 1;
}
