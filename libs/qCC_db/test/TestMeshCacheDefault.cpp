// qCC_db
#include <ccGenericMesh.h>

// Qt
#include <QObject>
#include <QTest>

// The default of the mesh GPU cache switch (ticket #3).
// A program of its own: nothing in this process calls SetGLCacheEnabled,
// so the check reads the untouched default.
class TestMeshCacheDefault : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void cacheIsOnByDefault()
	{
		QVERIFY(ccGenericMesh::IsGLCacheEnabled());
	}
};

QTEST_MAIN(TestMeshCacheDefault)
#include "TestMeshCacheDefault.moc"
