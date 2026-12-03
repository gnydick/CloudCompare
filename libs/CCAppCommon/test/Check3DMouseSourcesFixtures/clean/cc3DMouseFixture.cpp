// Fixture of Check3DMouseSources (must pass): brackets, a ; and ccLog:: only in comment lines.
// Not compiled.

//! Refuses an angle outside [float epsilon, pi)
// ccLog::Print in a line comment
/** ccLog::Print in a doc comment
 *  ccLog::Warning in a doc comment line
 **/
/* ccLog::Print in a block comment */
static int s_values[2]; // a ; here

void Fixture()
{
	cc3DMouseLog::Print(QStringLiteral("the log helper is the route"));
}
