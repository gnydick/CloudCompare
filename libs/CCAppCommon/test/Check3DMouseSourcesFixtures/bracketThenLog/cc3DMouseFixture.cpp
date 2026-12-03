// Fixture of Check3DMouseSources (rule 3 must fail): an unbalanced bracket line, then a ccLog call.
// Not compiled.

//! Refuses an angle outside [float epsilon, pi)
static int s_values[2]; // a ; and a \
continued line

void Fixture()
{
	ccLog::Print("must be found after the bracket line");
}
