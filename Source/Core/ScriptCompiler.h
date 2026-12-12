// Compiles a small JavaScript subset into ActionScript 2 bytecode (SWF DoAction).
// Supported: var, function declarations and expressions, if/else, while, do/while, for, break, continue, return,
// object and array literals, new, member/index access, calls, = += -= *= /= ++ --, + - * / %, comparisons,
// == != === !==, && || !, ?:, typeof, this, string/number/boolean/null/undefined literals, // and /* */ comments.
#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

namespace HtmlToSwf
{

struct ScriptError
{
	QString source; // file or block name
	int line = 0;
	QString message;
};

class ScriptCompiler
{
public:
	// Appends the bytecode of one source to the output; returns false and fills error on a syntax error.
	bool Compile(const QString& source, const QString& sourceName, QByteArray& out, ScriptError& error);
	// Names of top-level functions marked with "export" (callable from the engine).
	QStringList exported;
};

} // namespace HtmlToSwf
