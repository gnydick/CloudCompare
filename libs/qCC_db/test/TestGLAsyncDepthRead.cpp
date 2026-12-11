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

// Asynchronous depth read: ccGLAsyncDepthRead (needs an OpenGL 2.1 compatibility context)

#include "GLTestHarness.h"

// qCC_db
#include <ccGLAsyncDepthRead.h>
#include <ccGLDrawStats.h>

// Qt
#include <QElapsedTimer>
#include <QOpenGLContext>
#include <QObject>
#include <QOpenGLFramebufferObject>
#include <QStringList>
#include <QTest>

// System
#include <algorithm>
#include <deque>
#include <memory>

namespace
{
	//! Size of the test framebuffer (pixels). Large, so the heavy draws keep the GPU busy.
	constexpr int FboSize = 1024;
	//! The pixel that every test reads (the centre of the framebuffer)
	constexpr int ReadX = FboSize / 2;
	constexpr int ReadY = FboSize / 2;
	//! Half size of the quad, in normalized device coordinates
	constexpr float QuadHalf = 0.5f;
	//! Depth of the quad, in normalized device coordinates
	constexpr float QuadNdcZ = 0.5f;
	//! Window depth of the quad: (z_ndc + 1) / 2 with the default depth range
	constexpr float QuadDepth = (QuadNdcZ + 1.0f) / 2.0f;
	//! Full-screen quads of one scene draw, and of one overlay draw
	constexpr int SceneQuads   = 400;
	constexpr int OverlayQuads = 1;
	//! Longest time a test waits for a pending read (ms)
	constexpr qint64 PollTimeoutMs = 5000;

	//! Window coordinate (pixels) of a normalized device coordinate, with the full-size viewport
	float ToWindow(float ndc)
	{
		return (ndc + 1.0f) * 0.5f * FboSize;
	}

	//! A framebuffer with a depth attachment, bound, cleared, with identity matrices
	std::unique_ptr<QOpenGLFramebufferObject> MakeFbo(QOpenGLFunctions_2_1* gl)
	{
		QOpenGLFramebufferObjectFormat format;
		format.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
		format.setInternalTextureFormat(GL_RGBA8);
		format.setSamples(0);
		auto fbo = std::make_unique<QOpenGLFramebufferObject>(FboSize, FboSize, format);
		if (!fbo->isValid() || !fbo->bind())
		{
			return nullptr;
		}

		gl->glViewport(0, 0, FboSize, FboSize);
		gl->glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
		gl->glClearDepth(1.0);
		gl->glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
		gl->glMatrixMode(GL_PROJECTION);
		gl->glLoadIdentity();
		gl->glMatrixMode(GL_MODELVIEW);
		gl->glLoadIdentity();
		gl->glDisable(GL_CULL_FACE);
		return fbo;
	}

	//! Draws the quad at QuadNdcZ, centred on the read pixel, with depth writes on
	void DrawQuad(QOpenGLFunctions_2_1* gl)
	{
		gl->glEnable(GL_DEPTH_TEST);
		gl->glDepthMask(GL_TRUE);
		gl->glColor3f(1.0f, 1.0f, 1.0f);
		gl->glBegin(GL_QUADS);
		gl->glVertex3f(-QuadHalf, -QuadHalf, QuadNdcZ);
		gl->glVertex3f(QuadHalf, -QuadHalf, QuadNdcZ);
		gl->glVertex3f(QuadHalf, QuadHalf, QuadNdcZ);
		gl->glVertex3f(-QuadHalf, QuadHalf, QuadNdcZ);
		gl->glEnd();
	}

	//! Full-screen color-only quads: GPU work that leaves the depth buffer as it is
	void DrawHeavy(QOpenGLFunctions_2_1* gl, int quadCount)
	{
		gl->glDisable(GL_DEPTH_TEST);
		gl->glDepthMask(GL_FALSE);
		gl->glEnable(GL_BLEND);
		gl->glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		gl->glBegin(GL_QUADS);
		for (int i = 0; i < quadCount; ++i)
		{
			gl->glColor4f(0.5f, 0.25f, 0.125f, 0.01f);
			gl->glVertex3f(-1.0f, -1.0f, 0.0f);
			gl->glVertex3f(1.0f, -1.0f, 0.0f);
			gl->glVertex3f(1.0f, 1.0f, 0.0f);
			gl->glVertex3f(-1.0f, 1.0f, 0.0f);
		}
		gl->glEnd();
		gl->glDisable(GL_BLEND);
		gl->glDepthMask(GL_TRUE);
	}

	//! Synchronous read of one depth value (no pack buffer bound)
	GLfloat SyncDepth(QOpenGLFunctions_2_1* gl)
	{
		GLfloat depth = -1.0f;
		gl->glReadPixels(ReadX, ReadY, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &depth);
		return depth;
	}

	//! Models the frame limit of swapBuffers: at most 'QueuedFrames' frames queued ahead of the GPU
	/** A fence ends each frame. Before frame k, the CPU waits for the fence of frame k - QueuedFrames
	    (a driver's pre-rendered frame limit). The functions come from the context's resolver (GL 3.2 / ARB_sync).
	**/
	class FrameThrottle
	{
	  public:
		static constexpr std::size_t QueuedFrames = 2;

		//! False when the context has no sync objects
		bool init()
		{
			QOpenGLContext* context = QOpenGLContext::currentContext();
			if (!context)
			{
				return false;
			}
			m_fenceSync      = reinterpret_cast<PFNGLFENCESYNCPROC>(context->getProcAddress("glFenceSync"));
			m_clientWaitSync = reinterpret_cast<PFNGLCLIENTWAITSYNCPROC>(context->getProcAddress("glClientWaitSync"));
			m_deleteSync     = reinterpret_cast<PFNGLDELETESYNCPROC>(context->getProcAddress("glDeleteSync"));
			return m_fenceSync && m_clientWaitSync && m_deleteSync;
		}

		~FrameThrottle()
		{
			// the context of the test is still current here (the harness outlives the throttle)
			for (GLsync fence : m_fences)
			{
				m_deleteSync(fence);
			}
		}

		//! Before a frame: waits until at most QueuedFrames - 1 earlier frames are still on the GPU
		/** \return false if the wait fails or takes more than one second
		 **/
		bool beginFrame()
		{
			if (m_fences.size() < QueuedFrames)
			{
				return true;
			}
			GLsync       oldest = m_fences.front();
			const GLenum result = m_clientWaitSync(oldest, GL_SYNC_FLUSH_COMMANDS_BIT, 1000000000ull);
			m_deleteSync(oldest);
			m_fences.pop_front();
			return result == GL_ALREADY_SIGNALED || result == GL_CONDITION_SATISFIED;
		}

		//! After a frame: the fence of this frame
		void endFrame()
		{
			m_fences.push_back(m_fenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0));
		}

	  private:
		PFNGLFENCESYNCPROC      m_fenceSync      = nullptr;
		PFNGLCLIENTWAITSYNCPROC m_clientWaitSync = nullptr;
		PFNGLDELETESYNCPROC     m_deleteSync     = nullptr;
		std::deque<GLsync>      m_fences;
	};

	GLint Binding(QOpenGLFunctions_2_1* gl, GLenum name)
	{
		GLint value = -1;
		gl->glGetIntegerv(name, &value);
		return value;
	}

	//! How a frame of FrameOrderRun tests its pending read
	enum class FramePoll
	{
		//! One ccGLAsyncDepthRead::poll
		Once,
		//! Positive control, a poll that waits for the GPU: it polls until the result is there
		UntilReady
	};

	//! What the polls of FrameOrderRun did, as counts and states. It holds no time: no check on it can read a clock.
	struct FrameOrderRecord
	{
		//! Why the run stopped early (empty: it made all its reads)
		QString stopped;
		int     frames = 0;
		//! Results taken
		int reads = 0;
		//! Tests of a pending read, at the start of a frame
		int polls = 0;
		//! Of those: the tests that came back with no result (the GPU had not passed the marker)
		int notReadyPolls = 0;
		//! Of those: the ones that changed the depth of the caller or ended the request
		int notReadyPollsWithEffect = 0;
		//! Results that are not the depth of the quad
		int           wrongDepths     = 0;
		std::uint32_t requestsStarted = 0;
		std::uint32_t readsNotReady   = 0;
	};

	//! The app's frame order: scene, start (marker after the scene), overlay; the next frame tests the read before its scene
	/** At most FrameThrottle::QueuedFrames frames are queued, as with swapBuffers. So when a frame begins,
	    the GPU still has the scene of the frame before it: the marker of that frame is not passed yet.
	    \param maxPollNs the longest test of a pending read: a measure to print, never a part of the record
	**/
	FrameOrderRecord FrameOrderRun(QOpenGLFunctions_2_1* gl, FrameThrottle& throttle, FramePoll framePoll, int readCount, qint64& maxPollNs)
	{
		//! The value that no depth read gives
		constexpr GLfloat NoDepth = -1.0f;

		FrameOrderRecord   record;
		ccGLDrawStats      stats;
		ccGLAsyncDepthRead read;
		QElapsedTimer      total;
		total.start();
		maxPollNs = 0;
		while (record.reads < readCount && record.stopped.isEmpty())
		{
			// the swapBuffers limit: outside the poll
			if (!throttle.beginFrame())
			{
				record.stopped = "the frame throttle wait failed";
				break;
			}
			// the frame begins: test the pending request before any draw of this frame
			if (read.state() == ccGLAsyncDepthRead::State::Pending)
			{
				GLfloat       depth = NoDepth;
				QElapsedTimer pollTimer;
				pollTimer.start();
				bool ready = read.poll(gl, depth, &stats);
				while (framePoll == FramePoll::UntilReady && !ready && total.elapsed() < PollTimeoutMs)
				{
					ready = read.poll(gl, depth, &stats);
				}
				maxPollNs = std::max(maxPollNs, pollTimer.nsecsElapsed());
				++record.polls;
				if (ready)
				{
					++record.reads;
					if (qAbs(depth - QuadDepth) >= 1.0e-6f)
					{
						++record.wrongDepths;
					}
				}
				else
				{
					++record.notReadyPolls;
					if (depth != NoDepth || read.state() != ccGLAsyncDepthRead::State::Pending)
					{
						++record.notReadyPollsWithEffect;
					}
				}
			}
			DrawHeavy(gl, SceneQuads); // the scene
			if (read.state() == ccGLAsyncDepthRead::State::Idle && record.reads < readCount)
			{
				if (!read.start(gl, ReadX, ReadY, &stats))
				{
					record.stopped = "start failed";
				}
			}
			DrawHeavy(gl, OverlayQuads); // the overlay, after the marker
			throttle.endFrame();
			++record.frames;
			// liveness only: a run that never ends stops here
			if (total.elapsed() >= PollTimeoutMs)
			{
				record.stopped = "the reads never became ready";
			}
		}
		record.requestsStarted = stats.pickRequestsStarted;
		record.readsNotReady   = stats.pickReadsNotReady;
		read.releaseGL(gl);
		return record;
	}

	//! Why the polls of a run wait for the GPU, or read without a result, from what they did (no clock)
	/** In FrameOrderRun the GPU is behind when a frame begins. A poll that does not wait then comes back
	    with no result, and changes nothing. A poll that waits always comes back with the result.
	    \return empty when the polls did not wait
	**/
	QString FrameOrderWaitFault(const FrameOrderRecord& record)
	{
		QStringList faults;
		if (record.notReadyPolls == 0)
		{
			faults << "no poll came back without a result: the poll waits for the GPU";
		}
		if (record.notReadyPollsWithEffect != 0)
		{
			faults << QString("%1 poll(s) with no result changed the depth or ended the request").arg(record.notReadyPollsWithEffect);
		}
		if (record.readsNotReady != 0)
		{
			faults << QString("%1 read(s) before the marker was ready").arg(record.readsNotReady);
		}
		return faults.join("; ");
	}
	//! Draws the quad in a new framebuffer of the current context, reads its depth with 'read', and waits for the value
	/** \return empty when the read gives the depth of the quad with no GL error; else what went wrong
	 **/
	QString ReadQuadDepthFault(QOpenGLFunctions_2_1* gl, ccGLAsyncDepthRead& read)
	{
		auto fbo = MakeFbo(gl);
		if (!fbo)
		{
			return "no framebuffer";
		}
		DrawQuad(gl);
		if (gl->glGetError() != GL_NO_ERROR)
		{
			return "GL error before the read (the test, not the class)";
		}
		if (!read.start(gl, ReadX, ReadY, nullptr))
		{
			return "start failed";
		}
		GLfloat       depth = -1.0f;
		QElapsedTimer timer;
		timer.start();
		bool ready = false;
		while (!ready && timer.elapsed() < PollTimeoutMs)
		{
			ready = read.poll(gl, depth, nullptr);
		}
		const GLenum error = gl->glGetError();
		if (error != GL_NO_ERROR)
		{
			return QString("GL error 0x%1").arg(error, 0, 16);
		}
		if (!ready)
		{
			return "the read never became ready";
		}
		if (qAbs(depth - QuadDepth) >= 1.0e-6f)
		{
			return QString("depth = %1").arg(depth);
		}
		return {};
	}
} // namespace

class TestGLAsyncDepthRead : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	//! View rule for this raw-GL test: the quad is centred on the read pixel and fully inside the viewport
	void viewHoldsTheQuad()
	{
		const float left   = ToWindow(-QuadHalf);
		const float right  = ToWindow(QuadHalf);
		const float bottom = ToWindow(-QuadHalf);
		const float top    = ToWindow(QuadHalf);
		QCOMPARE((left + right) / 2.0f, static_cast<float>(ReadX));
		QCOMPARE((bottom + top) / 2.0f, static_cast<float>(ReadY));
		QVERIFY(left >= 0.0f && right <= FboSize);
		QVERIFY(bottom >= 0.0f && top <= FboSize);
		QVERIFY(QuadNdcZ > -1.0f && QuadNdcZ < 1.0f);
	}

	void resultEqualsSyncRead()
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();
		QOpenGLFunctions_2_1* gl  = h.gl();
		auto                  fbo = MakeFbo(gl);
		QVERIFY(fbo);
		DrawQuad(gl);

		ccGLDrawStats      stats;
		ccGLAsyncDepthRead read;
		QCOMPARE(read.state(), ccGLAsyncDepthRead::State::Idle);
		const GLint fboBefore = Binding(gl, GL_FRAMEBUFFER_BINDING);
		QVERIFY(read.start(gl, ReadX, ReadY, &stats));
		QCOMPARE(read.state(), ccGLAsyncDepthRead::State::Pending);
		QCOMPARE(stats.pickRequestsStarted, std::uint32_t(1));
		// the class binds no FBO, and leaves the pack buffer binding at 0
		QCOMPARE(Binding(gl, GL_FRAMEBUFFER_BINDING), fboBefore);
		QCOMPARE(Binding(gl, GL_PIXEL_PACK_BUFFER_BINDING), 0);

		GLfloat       depth = -1.0f;
		QElapsedTimer timer;
		timer.start();
		while (!read.poll(gl, depth, &stats))
		{
			QVERIFY2(timer.elapsed() < PollTimeoutMs, "the read never became ready");
		}
		QCOMPARE(read.state(), ccGLAsyncDepthRead::State::Idle);
		QCOMPARE(Binding(gl, GL_PIXEL_PACK_BUFFER_BINDING), 0);
		QCOMPARE(Binding(gl, GL_FRAMEBUFFER_BINDING), fboBefore);

		QCOMPARE(depth, SyncDepth(gl));
		// positive control: the quad is there, so the value is not the clear depth
		QVERIFY(qAbs(depth - QuadDepth) < 1.0e-6f);
		QCOMPARE(stats.pickReadsNotReady, std::uint32_t(0));
		QCOMPARE(static_cast<int>(gl->glGetError()), GL_NO_ERROR);

		read.releaseGL(gl);
		QCOMPARE(read.state(), ccGLAsyncDepthRead::State::Idle);
		QCOMPARE(static_cast<int>(gl->glGetError()), GL_NO_ERROR);
	}

	//! In the app's frame order (FrameOrderRun), a poll never waits for the GPU (FrameOrderWaitFault)
	/** The check reads what the polls did, never a clock: the load of the machine cannot fail it (#256).
	    The poll time is printed only (a measure).
	**/
	void pollNeverWaitsInFrameOrder()
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();
		QOpenGLFunctions_2_1* gl  = h.gl();
		auto                  fbo = MakeFbo(gl);
		QVERIFY(fbo);
		DrawQuad(gl);

		constexpr int Reads = 20;
		FrameThrottle throttle;
		if (!throttle.init())
		{
			qWarning("No sync objects (glFenceSync): the frame throttle cannot model swapBuffers");
			CC_GL_SKIP();
		}
		qint64                 maxPollNs = 0;
		const FrameOrderRecord record    = FrameOrderRun(gl, throttle, FramePoll::Once, Reads, maxPollNs);

		qInfo("pollNeverWaitsInFrameOrder: %d polls (%d not ready), %d reads, %d frames; max poll time = %.3f ms (a measure, not a check)",
		      record.polls,
		      record.notReadyPolls,
		      record.reads,
		      record.frames,
		      maxPollNs / 1.0e6);
		QVERIFY2(record.stopped.isEmpty(), qPrintable(record.stopped));
		QCOMPARE(record.reads, Reads);
		QCOMPARE(record.requestsStarted, std::uint32_t(Reads));
		QCOMPARE(record.wrongDepths, 0);
		const QString why = FrameOrderWaitFault(record);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		QCOMPARE(static_cast<int>(gl->glGetError()), GL_NO_ERROR);
	}

	//! Positive control of FrameOrderWaitFault: it names a run whose polls wait for the GPU
	void frameOrderWaitFaultSeesPollsThatWait()
	{
		// the rules, on written records
		{
			FrameOrderRecord good;
			good.polls         = 25;
			good.reads         = 20;
			good.notReadyPolls = 5;
			QVERIFY2(FrameOrderWaitFault(good).isEmpty(), qPrintable(FrameOrderWaitFault(good)));

			FrameOrderRecord withEffect  = good;
			withEffect.notReadyPollsWithEffect = 2;
			QCOMPARE(FrameOrderWaitFault(withEffect), QString("2 poll(s) with no result changed the depth or ended the request"));

			FrameOrderRecord readEarly = good;
			readEarly.readsNotReady    = 1;
			QCOMPARE(FrameOrderWaitFault(readEarly), QString("1 read(s) before the marker was ready"));
		}

		// a real run, same frames and same GPU work, with a poll that waits for the GPU
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();
		QOpenGLFunctions_2_1* gl  = h.gl();
		auto                  fbo = MakeFbo(gl);
		QVERIFY(fbo);
		DrawQuad(gl);

		constexpr int Reads = 20;
		FrameThrottle throttle;
		if (!throttle.init())
		{
			qWarning("No sync objects (glFenceSync): the frame throttle cannot model swapBuffers");
			CC_GL_SKIP();
		}
		qint64                 maxPollNs = 0;
		const FrameOrderRecord record    = FrameOrderRun(gl, throttle, FramePoll::UntilReady, Reads, maxPollNs);

		qInfo("frameOrderWaitFaultSeesPollsThatWait: %d polls (%d not ready), %d reads, %d frames; max poll time = %.3f ms (a measure, not a check)",
		      record.polls,
		      record.notReadyPolls,
		      record.reads,
		      record.frames,
		      maxPollNs / 1.0e6);
		QVERIFY2(record.stopped.isEmpty(), qPrintable(record.stopped));
		QCOMPARE(record.reads, Reads);
		QCOMPARE(record.wrongDepths, 0);
		// the check of pollNeverWaitsInFrameOrder, on this run: it fails (each run prints it as XFAIL; a pass here is an XPASS failure)
		const QString why = FrameOrderWaitFault(record);
		QEXPECT_FAIL("", "positive control: the polls of this run wait for the GPU", Continue);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		QCOMPARE(why, QString("no poll came back without a result: the poll waits for the GPU"));
		QCOMPARE(static_cast<int>(gl->glGetError()), GL_NO_ERROR);
	}

	//! Measurement only (no assert on time): a poll queued after more scene draws waits for them
	void pollAfterLaterDrawsCost()
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();
		QOpenGLFunctions_2_1* gl  = h.gl();
		auto                  fbo = MakeFbo(gl);
		QVERIFY(fbo);
		DrawQuad(gl);

		constexpr int      Cycles = 20;
		ccGLAsyncDepthRead read;
		qint64             maxPollNs     = 0;
		int                notReadyPolls = 0;
		int                totalPolls    = 0;
		for (int cycle = 0; cycle < Cycles; ++cycle)
		{
			DrawHeavy(gl, SceneQuads);
			QVERIFY(read.start(gl, ReadX, ReadY, nullptr));

			GLfloat       depth = -1.0f;
			QElapsedTimer wait;
			wait.start();
			while (true)
			{
				DrawHeavy(gl, SceneQuads); // queued after the marker, before the poll
				QElapsedTimer pollTimer;
				pollTimer.start();
				const bool ready = read.poll(gl, depth, nullptr);
				maxPollNs        = std::max(maxPollNs, pollTimer.nsecsElapsed());
				++totalPolls;
				if (ready)
				{
					break;
				}
				++notReadyPolls;
				QVERIFY2(wait.elapsed() < PollTimeoutMs, "the read never became ready");
			}
			QVERIFY(qAbs(depth - QuadDepth) < 1.0e-6f);
		}

		qInfo("pollAfterLaterDrawsCost: max poll time = %.3f ms over %d polls (%d not ready), %d cycles",
		      maxPollNs / 1.0e6, totalPolls, notReadyPolls, Cycles);
		QCOMPARE(static_cast<int>(gl->glGetError()), GL_NO_ERROR);
		read.releaseGL(gl);
	}

	void cancelDropsPending()
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();
		QOpenGLFunctions_2_1* gl  = h.gl();
		auto                  fbo = MakeFbo(gl);
		QVERIFY(fbo);
		DrawQuad(gl);

		ccGLAsyncDepthRead read;
		QVERIFY(read.start(gl, ReadX, ReadY, nullptr));
		read.cancel();
		QCOMPARE(read.state(), ccGLAsyncDepthRead::State::Idle);
		GLfloat depth = -1.0f;
		QVERIFY(!read.poll(gl, depth, nullptr));
		QCOMPARE(depth, -1.0f);
		QCOMPARE(static_cast<int>(gl->glGetError()), GL_NO_ERROR);

		// the objects are reused by the next request
		QVERIFY(read.start(gl, ReadX, ReadY, nullptr));
		QElapsedTimer timer;
		timer.start();
		while (!read.poll(gl, depth, nullptr))
		{
			QVERIFY2(timer.elapsed() < PollTimeoutMs, "the read never became ready");
		}
		QVERIFY(qAbs(depth - QuadDepth) < 1.0e-6f);
		QCOMPARE(static_cast<int>(gl->glGetError()), GL_NO_ERROR);
		read.releaseGL(gl);
	}

	//! start() while a request is pending replaces it: the poll gives the value of the second start
	void startTwiceThenPoll()
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();
		QOpenGLFunctions_2_1* gl  = h.gl();
		auto                  fbo = MakeFbo(gl);
		QVERIFY(fbo);
		DrawQuad(gl);

		ccGLDrawStats      stats;
		ccGLAsyncDepthRead read;
		// first request: a pixel off the quad (the clear depth 1.0)
		QVERIFY(read.start(gl, 1, 1, &stats));
		// second request: the read pixel on the quad
		QVERIFY(read.start(gl, ReadX, ReadY, &stats));
		QCOMPARE(read.state(), ccGLAsyncDepthRead::State::Pending);
		QCOMPARE(stats.pickRequestsStarted, std::uint32_t(2));

		GLfloat       depth = -1.0f;
		QElapsedTimer timer;
		timer.start();
		while (!read.poll(gl, depth, &stats))
		{
			QVERIFY2(timer.elapsed() < PollTimeoutMs, "the read never became ready");
		}
		QVERIFY2(qAbs(depth - QuadDepth) < 1.0e-6f, qPrintable(QString("depth = %1").arg(depth)));
		// one result only: the first request is gone
		QCOMPARE(read.state(), ccGLAsyncDepthRead::State::Idle);
		QVERIFY(!read.poll(gl, depth, &stats));
		QCOMPARE(static_cast<int>(gl->glGetError()), GL_NO_ERROR);
		read.releaseGL(gl);
	}

	void emptyPixelGivesOne()
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();
		QOpenGLFunctions_2_1* gl  = h.gl();
		auto                  fbo = MakeFbo(gl);
		QVERIFY(fbo);

		ccGLAsyncDepthRead read;
		QVERIFY(read.start(gl, ReadX, ReadY, nullptr));
		GLfloat       depth = -1.0f;
		QElapsedTimer timer;
		timer.start();
		while (!read.poll(gl, depth, nullptr))
		{
			QVERIFY2(timer.elapsed() < PollTimeoutMs, "the read never became ready");
		}
		QCOMPARE(depth, 1.0f);
		QCOMPARE(static_cast<int>(gl->glGetError()), GL_NO_ERROR);
		read.releaseGL(gl);
	}

	void noFunctionsGivesNoRequest()
	{
		ccGLDrawStats      stats;
		ccGLAsyncDepthRead read;
		QVERIFY(!read.start(nullptr, ReadX, ReadY, &stats));
		QCOMPARE(read.state(), ccGLAsyncDepthRead::State::Idle);
		QCOMPARE(stats.pickRequestsStarted, std::uint32_t(0));
		GLfloat depth = -1.0f;
		QVERIFY(!read.poll(nullptr, depth, &stats));
	}

	void activeQueryGivesNoRequest()
	{
		// a GL_SAMPLES_PASSED query of the caller is active: the class must not end it
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();
		QOpenGLFunctions_2_1* gl  = h.gl();
		auto                  fbo = MakeFbo(gl);
		QVERIFY(fbo);

		GLuint callerQuery = 0;
		gl->glGenQueries(1, &callerQuery);
		gl->glBeginQuery(GL_SAMPLES_PASSED, callerQuery);
		ccGLAsyncDepthRead read;
		QVERIFY(!read.start(gl, ReadX, ReadY, nullptr));
		QCOMPARE(read.state(), ccGLAsyncDepthRead::State::Idle);
		GLint current = 0;
		gl->glGetQueryiv(GL_SAMPLES_PASSED, GL_CURRENT_QUERY, &current);
		QCOMPARE(current, static_cast<GLint>(callerQuery));
		gl->glEndQuery(GL_SAMPLES_PASSED);
		gl->glDeleteQueries(1, &callerQuery);
		QCOMPARE(static_cast<int>(gl->glGetError()), GL_NO_ERROR);
		read.releaseGL(gl);
	}

	//! The context of the GL objects ends with no releaseGL (a context that is created again, #81):
	//! a read in the next context gives the depth, with GL objects of that context
	void contextEndThenReadInNewContext()
	{
		GLTestHarnessPair pair;
		if (!pair.createFirst())
			CC_GL_SKIP();
		ccGLAsyncDepthRead read;
		// positive control: with no end of the context, the checks pass (twice: the second read uses the objects again)
		QCOMPARE(ReadQuadDepthFault(pair.first->gl(), read), QString());
		QCOMPARE(ReadQuadDepthFault(pair.first->gl(), read), QString());
		// a request is pending when the context ends
		QVERIFY(read.start(pair.first->gl(), ReadX, ReadY, nullptr));

		// the context ends first: the subject of the test (the GL objects of 'read' end with it)
		GLTestHarness::DestroyContextBeforeTestObjects(pair.first);
		QCOMPARE(read.state(), ccGLAsyncDepthRead::State::Idle);

		QVERIFY(pair.createSecond(GLTestHarnessPair::Sharing::NotShared));
		QOpenGLFunctions_2_1* gl = pair.second->gl();
		QCOMPARE(ReadQuadDepthFault(gl, read), QString());
		read.releaseGL(gl);
		QCOMPARE(static_cast<int>(gl->glGetError()), GL_NO_ERROR);
	}

	//! GL objects of a live context are not used in another context: no request there, and no GL call with their names
	void otherLiveContextGivesNoRequest()
	{
		GLTestHarnessPair pair;
		if (!pair.createFirst())
			CC_GL_SKIP();
		ccGLAsyncDepthRead read;
		QCOMPARE(ReadQuadDepthFault(pair.first->gl(), read), QString());
		const int firstBuffers = GLTestHarness::LiveBufferObjectCount();
		QVERIFY(firstBuffers > 0);

		QVERIFY(pair.createSecond(GLTestHarnessPair::Sharing::NotShared));
		QOpenGLFunctions_2_1* gl2 = pair.second->gl();
		{
			auto fbo = MakeFbo(gl2);
			QVERIFY(fbo);
			DrawQuad(gl2);
			const int secondBuffers = GLTestHarness::LiveBufferObjectCount();
			QVERIFY(!read.start(gl2, ReadX, ReadY, nullptr));
			QCOMPARE(read.state(), ccGLAsyncDepthRead::State::Idle);
			GLfloat depth = -1.0f;
			QVERIFY(!read.poll(gl2, depth, nullptr));
			QCOMPARE(depth, -1.0f);
			// a release in the wrong context deletes nothing of it, and keeps the objects of the first context
			read.releaseGL(gl2);
			QCOMPARE(static_cast<int>(gl2->glGetError()), GL_NO_ERROR);
			QCOMPARE(GLTestHarness::LiveBufferObjectCount(), secondBuffers);
		}

		// the first context still has its objects: the read works there, and the release deletes them
		pair.first->makeCurrent();
		QOpenGLFunctions_2_1* gl1 = pair.first->gl();
		QCOMPARE(GLTestHarness::LiveBufferObjectCount(), firstBuffers);
		QCOMPARE(ReadQuadDepthFault(gl1, read), QString());
		QCOMPARE(GLTestHarness::LiveBufferObjectCount(), firstBuffers);
		read.releaseGL(gl1);
		QCOMPARE(GLTestHarness::LiveBufferObjectCount(), firstBuffers - 1);
		QCOMPARE(static_cast<int>(gl1->glGetError()), GL_NO_ERROR);
	}
};

QTEST_MAIN(TestGLAsyncDepthRead)
#include "TestGLAsyncDepthRead.moc"
