#include "ScriptCompiler.h"

#include <QHash>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace HtmlToSwf
{

namespace
{
// ------------------------------------------------------------------------------------------- lexer
struct Token
{
	enum Type { End, Ident, Number, String, Punct } type = End;
	QString text;
	double number = 0;
	int line = 1;
	bool newlineBefore = false;
};

struct CompileFailure
{
	int line;
	QString message;
};

std::vector<Token> Lex(const QString& src)
{
	std::vector<Token> tokens;
	int i = 0, line = 1;
	bool newline = false;
	const int n = src.size();
	static const char* puncts[] = { ">>>=", "===", "!==", ">>>", "<<=", ">>=", "==", "!=", "<=", ">=", "&&", "||", "++", "--",
		                              "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<", ">>", nullptr };
	while (i < n)
	{
		const QChar c = src[i];
		if (c == '\n') { ++line; newline = true; ++i; continue; }
		if (c.isSpace()) { ++i; continue; }
		if (c == '/' && i + 1 < n && src[i + 1] == '/')
		{
			while (i < n && src[i] != '\n') ++i;
			continue;
		}
		if (c == '/' && i + 1 < n && src[i + 1] == '*')
		{
			i += 2;
			while (i + 1 < n && !(src[i] == '*' && src[i + 1] == '/'))
			{
				if (src[i] == '\n') { ++line; newline = true; }
				++i;
			}
			i += 2;
			continue;
		}
		Token t;
		t.line = line;
		t.newlineBefore = newline;
		newline = false;
		if (c.isLetter() || c == '_' || c == '$')
		{
			int s = i;
			while (i < n && (src[i].isLetterOrNumber() || src[i] == '_' || src[i] == '$')) ++i;
			t.type = Token::Ident;
			t.text = src.mid(s, i - s);
		}
		else if (c.isDigit() || (c == '.' && i + 1 < n && src[i + 1].isDigit()))
		{
			int s = i;
			if (c == '0' && i + 1 < n && (src[i + 1] == 'x' || src[i + 1] == 'X'))
			{
				i += 2;
				while (i < n && QString("0123456789abcdefABCDEF").contains(src[i])) ++i;
				t.number = double(src.mid(s + 2, i - s - 2).toLongLong(nullptr, 16));
			}
			else
			{
				while (i < n && (src[i].isDigit() || src[i] == '.')) ++i;
				if (i < n && (src[i] == 'e' || src[i] == 'E'))
				{
					++i;
					if (i < n && (src[i] == '+' || src[i] == '-')) ++i;
					while (i < n && src[i].isDigit()) ++i;
				}
				t.number = src.mid(s, i - s).toDouble();
			}
			t.type = Token::Number;
		}
		else if (c == '"' || c == '\'')
		{
			const QChar q = c;
			++i;
			QString s;
			while (i < n && src[i] != q)
			{
				QChar ch = src[i++];
				if (ch == '\n') ++line;
				if (ch == '\\' && i < n)
				{
					const QChar e = src[i++];
					if (e == 'n') ch = '\n';
					else if (e == 't') ch = '\t';
					else if (e == 'r') ch = '\r';
					else if (e == 'u' && i + 4 <= n) { ch = QChar(src.mid(i, 4).toUShort(nullptr, 16)); i += 4; }
					else ch = e;
				}
				s += ch;
			}
			if (i >= n)
				throw CompileFailure{ t.line, "Unterminated string" };
			++i;
			t.type = Token::String;
			t.text = s;
		}
		else
		{
			t.type = Token::Punct;
			bool matched = false;
			for (int k = 0; puncts[k]; ++k)
			{
				const int len = int(strlen(puncts[k]));
				if (src.mid(i, len) == QLatin1String(puncts[k]))
				{
					t.text = puncts[k];
					i += len;
					matched = true;
					break;
				}
			}
			if (!matched)
			{
				t.text = c;
				++i;
			}
		}
		tokens.push_back(t);
	}
	Token end;
	end.line = line;
	end.newlineBefore = true;
	tokens.push_back(end);
	return tokens;
}

// ------------------------------------------------------------------------------------------- AST
struct Func;
struct Expr;
struct Stmt;
using ExprP = std::unique_ptr<Expr>;
using StmtP = std::unique_ptr<Stmt>;

struct Func
{
	QString name;
	QStringList params;
	std::vector<StmtP> body;
};

struct Expr
{
	enum Kind { Num, Str, Bool, Null, Undef, This, Ident, Member, Index, Call, New, Unary, Binary, Logical, Cond, Assign, Object, Array, Function, Update } kind;
	int line = 0;
	double num = 0;
	QString str; // identifier, member name, operator
	ExprP a, b, c;
	std::vector<ExprP> list;
	QStringList keys;
	std::shared_ptr<Func> fn;
};

struct Stmt
{
	enum Kind { Var, ExprStmt, If, While, DoWhile, For, Return, Break, Continue, Block, FunctionDecl, Empty } kind;
	int line = 0;
	QStringList names;          // Var
	std::vector<ExprP> inits;   // Var (nullptr = no init)
	ExprP expr, cond, step;     // ExprStmt / If / loops / Return
	StmtP init, body, elseBody; // For init, loop body, if branches
	std::vector<StmtP> block;
	std::shared_ptr<Func> fn;
};

// ------------------------------------------------------------------------------------------- parser
class Parser
{
public:
	explicit Parser(std::vector<Token> t) : m_t(std::move(t)) {}
	QStringList exported;

	std::vector<StmtP> Program()
	{
		std::vector<StmtP> out;
		while (Peek().type != Token::End)
		{
			if (IsIdent("export"))
			{
				Next();
				if (!IsIdent("function"))
					Fail("'export' must be followed by a function declaration");
				StmtP s = Statement();
				exported << s->fn->name;
				out.push_back(std::move(s));
				continue;
			}
			out.push_back(Statement());
		}
		return out;
	}

private:
	const Token& Peek(int o = 0) const { return m_t[std::min(m_p + o, int(m_t.size()) - 1)]; }
	Token Next() { Token t = Peek(); if (m_p < int(m_t.size()) - 1) ++m_p; return t; }
	bool IsP(const char* p) const { return Peek().type == Token::Punct && Peek().text == QLatin1String(p); }
	bool IsIdent(const char* k) const { return Peek().type == Token::Ident && Peek().text == QLatin1String(k); }
	bool Accept(const char* p) { if (IsP(p)) { Next(); return true; } return false; }
	[[noreturn]] void Fail(const QString& msg) const { throw CompileFailure{ Peek().line, msg }; }
	void Expect(const char* p)
	{
		if (!Accept(p))
			Fail(QString("Expected '%1' but found '%2'").arg(p, Peek().type == Token::End ? "end of script" : Peek().text));
	}
	QString ExpectIdent()
	{
		if (Peek().type != Token::Ident)
			Fail(QString("Expected a name but found '%1'").arg(Peek().text));
		return Next().text;
	}
	void EndStatement()
	{
		if (Accept(";"))
			return;
		if (IsP("}") || Peek().type == Token::End || Peek().newlineBefore)
			return;
		Fail(QString("Expected ';' but found '%1'").arg(Peek().text));
	}

	std::shared_ptr<Func> FunctionRest(const QString& name)
	{
		auto f = std::make_shared<Func>();
		f->name = name;
		Expect("(");
		if (!IsP(")"))
		{
			do f->params << ExpectIdent();
			while (Accept(","));
		}
		Expect(")");
		Expect("{");
		while (!IsP("}"))
		{
			if (Peek().type == Token::End)
				Fail("Missing '}' at the end of a function");
			f->body.push_back(Statement());
		}
		Expect("}");
		return f;
	}

	StmtP Statement()
	{
		auto s = std::make_unique<Stmt>();
		s->line = Peek().line;
		if (Accept(";")) { s->kind = Stmt::Empty; return s; }
		if (IsP("{"))
		{
			Next();
			s->kind = Stmt::Block;
			while (!IsP("}"))
			{
				if (Peek().type == Token::End) Fail("Missing '}'");
				s->block.push_back(Statement());
			}
			Expect("}");
			return s;
		}
		if (Peek().type == Token::Ident)
		{
			const QString k = Peek().text;
			if (k == "var" || k == "let" || k == "const")
			{
				Next();
				s->kind = Stmt::Var;
				do
				{
					s->names << ExpectIdent();
					s->inits.push_back(Accept("=") ? Assignment() : nullptr);
				} while (Accept(","));
				EndStatement();
				return s;
			}
			if (k == "function" && Peek(1).type == Token::Ident)
			{
				Next();
				s->kind = Stmt::FunctionDecl;
				s->fn = FunctionRest(ExpectIdent());
				return s;
			}
			if (k == "if")
			{
				Next();
				s->kind = Stmt::If;
				Expect("(");
				s->cond = Expression();
				Expect(")");
				s->body = Statement();
				if (IsIdent("else")) { Next(); s->elseBody = Statement(); }
				return s;
			}
			if (k == "while")
			{
				Next();
				s->kind = Stmt::While;
				Expect("(");
				s->cond = Expression();
				Expect(")");
				s->body = Statement();
				return s;
			}
			if (k == "do")
			{
				Next();
				s->kind = Stmt::DoWhile;
				s->body = Statement();
				if (!IsIdent("while")) Fail("Expected 'while' after a do block");
				Next();
				Expect("(");
				s->cond = Expression();
				Expect(")");
				EndStatement();
				return s;
			}
			if (k == "for")
			{
				Next();
				s->kind = Stmt::For;
				Expect("(");
				if (!IsP(";"))
				{
					if (IsIdent("var") || IsIdent("let"))
						s->init = Statement(); // consumes the ';'
					else
					{
						auto e = std::make_unique<Stmt>();
						e->kind = Stmt::ExprStmt;
						e->line = Peek().line;
						e->expr = Expression();
						s->init = std::move(e);
						Expect(";");
					}
				}
				else
					Expect(";");
				if (!IsP(";")) s->cond = Expression();
				Expect(";");
				if (!IsP(")")) s->step = Expression();
				Expect(")");
				s->body = Statement();
				return s;
			}
			if (k == "return")
			{
				Next();
				s->kind = Stmt::Return;
				if (!IsP(";") && !IsP("}") && !Peek().newlineBefore && Peek().type != Token::End)
					s->expr = Expression();
				EndStatement();
				return s;
			}
			if (k == "break" || k == "continue")
			{
				Next();
				s->kind = k == "break" ? Stmt::Break : Stmt::Continue;
				EndStatement();
				return s;
			}
		}
		s->kind = Stmt::ExprStmt;
		s->expr = Expression();
		EndStatement();
		return s;
	}

	ExprP Make(Expr::Kind k) { auto e = std::make_unique<Expr>(); e->kind = k; e->line = Peek().line; return e; }

	ExprP Expression()
	{
		ExprP e = Assignment();
		while (IsP(","))
		{
			// Comma operator: evaluate left for side effects, keep right.
			Next();
			auto c = Make(Expr::Binary);
			c->str = ",";
			c->a = std::move(e);
			c->b = Assignment();
			e = std::move(c);
		}
		return e;
	}

	ExprP Assignment()
	{
		ExprP left = Conditional();
		static const char* ops[] = { "=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>=", nullptr };
		for (int i = 0; ops[i]; ++i)
			if (IsP(ops[i]))
			{
				if (left->kind != Expr::Ident && left->kind != Expr::Member && left->kind != Expr::Index)
					Fail("Invalid assignment target");
				Next();
				auto a = Make(Expr::Assign);
				a->str = ops[i];
				a->a = std::move(left);
				a->b = Assignment();
				return a;
			}
		return left;
	}

	ExprP Conditional()
	{
		ExprP c = Binary(0);
		if (Accept("?"))
		{
			auto e = Make(Expr::Cond);
			e->a = std::move(c);
			e->b = Assignment();
			Expect(":");
			e->c = Assignment();
			return e;
		}
		return c;
	}

	int Precedence(const Token& t) const
	{
		if (t.type == Token::Ident && (t.text == "instanceof"))
			return 7;
		if (t.type != Token::Punct) return -1;
		static const QHash<QString, int> prec = {
			{ "||", 1 }, { "&&", 2 }, { "|", 3 }, { "^", 4 }, { "&", 5 },
			{ "==", 6 }, { "!=", 6 }, { "===", 6 }, { "!==", 6 },
			{ "<", 7 }, { ">", 7 }, { "<=", 7 }, { ">=", 7 },
			{ "<<", 8 }, { ">>", 8 }, { ">>>", 8 },
			{ "+", 9 }, { "-", 9 }, { "*", 10 }, { "/", 10 }, { "%", 10 } };
		return prec.value(t.text, -1);
	}

	ExprP Binary(int minPrec)
	{
		ExprP left = Unary();
		for (;;)
		{
			const int p = Precedence(Peek());
			if (p < 0 || p < minPrec) break;
			const QString op = Next().text;
			ExprP right = Binary(p + 1);
			auto e = Make(op == "&&" || op == "||" ? Expr::Logical : Expr::Binary);
			e->str = op;
			e->a = std::move(left);
			e->b = std::move(right);
			left = std::move(e);
		}
		return left;
	}

	ExprP Unary()
	{
		if (IsP("!") || IsP("-") || IsP("+") || IsP("~"))
		{
			auto e = Make(Expr::Unary);
			e->str = Next().text;
			e->a = Unary();
			return e;
		}
		if (IsIdent("typeof") || IsIdent("void") || IsIdent("delete"))
		{
			auto e = Make(Expr::Unary);
			e->str = Next().text;
			e->a = Unary();
			return e;
		}
		if (IsP("++") || IsP("--"))
		{
			auto e = Make(Expr::Update);
			e->str = Next().text;
			e->a = Unary();
			return e;
		}
		ExprP e = Postfix();
		if ((IsP("++") || IsP("--")) && !Peek().newlineBefore)
		{
			auto u = Make(Expr::Update);
			u->str = Next().text;
			u->a = std::move(e);
			return u;
		}
		return e;
	}

	ExprP Postfix()
	{
		ExprP e;
		if (IsIdent("new"))
		{
			Next();
			ExprP callee = Primary();
			while (IsP(".") || IsP("["))
				callee = MemberRest(std::move(callee));
			e = Make(Expr::New);
			e->a = std::move(callee);
			if (Accept("("))
				Arguments(e->list);
		}
		else
			e = Primary();
		for (;;)
		{
			if (IsP(".") || IsP("["))
				e = MemberRest(std::move(e));
			else if (IsP("("))
			{
				Next();
				auto c = Make(Expr::Call);
				c->a = std::move(e);
				Arguments(c->list);
				e = std::move(c);
			}
			else
				break;
		}
		return e;
	}

	ExprP MemberRest(ExprP obj)
	{
		if (Accept("."))
		{
			auto m = Make(Expr::Member);
			m->a = std::move(obj);
			if (Peek().type != Token::Ident) Fail("Expected a property name after '.'");
			m->str = Next().text;
			return m;
		}
		Expect("[");
		auto m = Make(Expr::Index);
		m->a = std::move(obj);
		m->b = Expression();
		Expect("]");
		return m;
	}

	void Arguments(std::vector<ExprP>& list)
	{
		if (!IsP(")"))
		{
			do list.push_back(Assignment());
			while (Accept(","));
		}
		Expect(")");
	}

	ExprP Primary()
	{
		const Token t = Peek();
		if (t.type == Token::Number) { Next(); auto e = Make(Expr::Num); e->num = t.number; return e; }
		if (t.type == Token::String) { Next(); auto e = Make(Expr::Str); e->str = t.text; return e; }
		if (Accept("("))
		{
			ExprP e = Expression();
			Expect(")");
			return e;
		}
		if (Accept("["))
		{
			auto e = Make(Expr::Array);
			if (!IsP("]"))
			{
				do { if (IsP("]")) break; e->list.push_back(Assignment()); } while (Accept(","));
			}
			Expect("]");
			return e;
		}
		if (Accept("{"))
		{
			auto e = Make(Expr::Object);
			if (!IsP("}"))
			{
				do
				{
					if (IsP("}")) break;
					const Token k = Next();
					if (k.type == Token::Number)
						e->keys << QString::number(k.number);
					else if (k.type == Token::Ident || k.type == Token::String)
						e->keys << k.text;
					else
						Fail("Expected a property name in an object literal");
					Expect(":");
					e->list.push_back(Assignment());
				} while (Accept(","));
			}
			Expect("}");
			return e;
		}
		if (t.type == Token::Ident)
		{
			Next();
			if (t.text == "true" || t.text == "false") { auto e = Make(Expr::Bool); e->num = t.text == "true"; return e; }
			if (t.text == "null") return Make(Expr::Null);
			if (t.text == "undefined") return Make(Expr::Undef);
			if (t.text == "this") return Make(Expr::This);
			if (t.text == "function")
			{
				auto e = Make(Expr::Function);
				QString name;
				if (Peek().type == Token::Ident) name = Next().text;
				e->fn = FunctionRest(QString());
				return e;
			}
			auto e = Make(Expr::Ident);
			e->str = t.text;
			return e;
		}
		Fail(t.type == Token::End ? QString("Unexpected end of script") : QString("Unexpected '%1'").arg(t.text));
	}

	std::vector<Token> m_t;
	int m_p = 0;
};

// ------------------------------------------------------------------------------------------- code generation
class Asm
{
public:
	void Op(int code, const QByteArray& payload = QByteArray())
	{
		QByteArray b;
		b.append(char(code));
		if (code >= 0x80)
		{
			b.append(char(payload.size() & 0xFF));
			b.append(char(payload.size() >> 8));
			b.append(payload);
		}
		m_items.push_back({ b, QString(), 0 });
	}
	void Label(const QString& l) { m_items.push_back({ QByteArray(), l, -1 }); }
	void Jump(int code, const QString& l) { m_items.push_back({ QByteArray(), l, code }); }
	void Raw(const QByteArray& b) { m_items.push_back({ b, QString(), 0 }); }

	void PushStr(const QString& s) { QByteArray p; p.append(char(0)); p.append(s.toUtf8()); p.append('\0'); Op(0x96, p); }
	void PushNum(double v)
	{
		QByteArray p;
		if (std::floor(v) == v && std::fabs(v) < 2147483647.0)
		{
			p.append(char(7));
			const qint32 i = qint32(v);
			for (int k = 0; k < 4; ++k) p.append(char((i >> (8 * k)) & 0xFF));
		}
		else
		{
			p.append(char(6));
			quint64 bits;
			memcpy(&bits, &v, 8);
			// SWF stores doubles as two little-endian 32-bit halves, high half first.
			const quint32 hi = quint32(bits >> 32), lo = quint32(bits);
			for (int k = 0; k < 4; ++k) p.append(char((hi >> (8 * k)) & 0xFF));
			for (int k = 0; k < 4; ++k) p.append(char((lo >> (8 * k)) & 0xFF));
		}
		Op(0x96, p);
	}
	void PushBool(bool b) { QByteArray p; p.append(char(5)); p.append(char(b ? 1 : 0)); Op(0x96, p); }
	void PushNull() { Op(0x96, QByteArray(1, char(2))); }
	void PushUndef() { Op(0x96, QByteArray(1, char(3))); }
	void PushReg(int r) { QByteArray p; p.append(char(4)); p.append(char(r)); Op(0x96, p); }
	void StoreReg(int r) { Op(0x87, QByteArray(1, char(r))); }

	QByteArray Assemble() const
	{
		QHash<QString, int> labels;
		int pos = 0;
		for (const Item& it : m_items)
		{
			if (it.jump == -1) { labels.insert(it.label, pos); continue; }
			pos += it.jump > 0 ? 5 : it.bytes.size();
		}
		QByteArray out;
		pos = 0;
		for (const Item& it : m_items)
		{
			if (it.jump == -1) continue;
			if (it.jump > 0)
			{
				pos += 5;
				const int off = labels.value(it.label) - pos;
				out.append(char(it.jump)); out.append(char(2)); out.append(char(0));
				out.append(char(off & 0xFF)); out.append(char((off >> 8) & 0xFF));
			}
			else
			{
				out.append(it.bytes);
				pos += it.bytes.size();
			}
		}
		return out;
	}

private:
	struct Item { QByteArray bytes; QString label; int jump; };
	std::vector<Item> m_items;
};

class CodeGen
{
public:
	void Body(Asm& a, const std::vector<StmtP>& stmts, bool topLevel)
	{
		// Function declarations are hoisted like in JavaScript.
		for (const StmtP& s : stmts)
			if (s->kind == Stmt::FunctionDecl)
				DefineFunction(a, *s->fn);
		for (const StmtP& s : stmts)
			if (s->kind != Stmt::FunctionDecl)
				Statement(a, *s, topLevel);
	}

private:
	QString NewLabel() { return QString("L%1").arg(m_label++); }

	void DefineFunction(Asm& a, const Func& f)
	{
		Asm body;
		std::vector<std::pair<QString, QString>> savedLoops;
		savedLoops.swap(m_loops);
		Body(body, f.body, false);
		m_loops.swap(savedLoops);
		const QByteArray code = body.Assemble();
		if (code.size() > 65535)
			throw CompileFailure{ 0, QString("Function '%1' is too large").arg(f.name) };
		QByteArray p;
		p.append(f.name.toUtf8()); p.append('\0');
		p.append(char(f.params.size() & 0xFF)); p.append(char(f.params.size() >> 8));
		for (const QString& prm : f.params) { p.append(prm.toUtf8()); p.append('\0'); }
		p.append(char(code.size() & 0xFF)); p.append(char(code.size() >> 8));
		a.Op(0x9B, p);
		a.Raw(code);
	}

	void Statement(Asm& a, const Stmt& s, bool topLevel)
	{
		switch (s.kind)
		{
		case Stmt::Empty:
		case Stmt::FunctionDecl:
			break;
		case Stmt::Block:
			for (const StmtP& c : s.block)
			{
				if (c->kind == Stmt::FunctionDecl)
					DefineFunction(a, *c->fn);
				else
					Statement(a, *c, topLevel);
			}
			break;
		case Stmt::Var:
			for (int i = 0; i < s.names.size(); ++i)
			{
				a.PushStr(s.names[i]);
				if (s.inits[size_t(i)])
				{
					Expression(a, *s.inits[size_t(i)]);
					a.Op(0x3C); // DefineLocal
				}
				else
					a.Op(0x41); // DefineLocal2
			}
			break;
		case Stmt::ExprStmt:
			ExpressionStatement(a, *s.expr);
			break;
		case Stmt::If:
		{
			const QString elseL = NewLabel(), endL = NewLabel();
			Expression(a, *s.cond);
			a.Op(0x12);
			a.Jump(0x9D, elseL);
			Statement(a, *s.body, topLevel);
			if (s.elseBody)
			{
				a.Jump(0x99, endL);
				a.Label(elseL);
				Statement(a, *s.elseBody, topLevel);
				a.Label(endL);
			}
			else
				a.Label(elseL);
			break;
		}
		case Stmt::While:
		{
			const QString top = NewLabel(), end = NewLabel();
			a.Label(top);
			Expression(a, *s.cond);
			a.Op(0x12);
			a.Jump(0x9D, end);
			m_loops.push_back({ end, top });
			Statement(a, *s.body, topLevel);
			m_loops.pop_back();
			a.Jump(0x99, top);
			a.Label(end);
			break;
		}
		case Stmt::DoWhile:
		{
			const QString top = NewLabel(), cont = NewLabel(), end = NewLabel();
			a.Label(top);
			m_loops.push_back({ end, cont });
			Statement(a, *s.body, topLevel);
			m_loops.pop_back();
			a.Label(cont);
			Expression(a, *s.cond);
			a.Jump(0x9D, top);
			a.Label(end);
			break;
		}
		case Stmt::For:
		{
			const QString top = NewLabel(), cont = NewLabel(), end = NewLabel();
			if (s.init)
				Statement(a, *s.init, topLevel);
			a.Label(top);
			if (s.cond)
			{
				Expression(a, *s.cond);
				a.Op(0x12);
				a.Jump(0x9D, end);
			}
			m_loops.push_back({ end, cont });
			Statement(a, *s.body, topLevel);
			m_loops.pop_back();
			a.Label(cont);
			if (s.step)
				ExpressionStatement(a, *s.step);
			a.Jump(0x99, top);
			a.Label(end);
			break;
		}
		case Stmt::Return:
			if (topLevel)
				throw CompileFailure{ s.line, "'return' outside of a function" };
			if (s.expr) Expression(a, *s.expr);
			else a.PushUndef();
			a.Op(0x3E);
			break;
		case Stmt::Break:
		case Stmt::Continue:
			if (m_loops.empty())
				throw CompileFailure{ s.line, "'break'/'continue' outside of a loop" };
			a.Jump(0x99, s.kind == Stmt::Break ? m_loops.back().first : m_loops.back().second);
			break;
		}
	}

	void ExpressionStatement(Asm& a, const Expr& e)
	{
		if (e.kind == Expr::Assign || e.kind == Expr::Update)
			Assign(a, e, false);
		else
		{
			Expression(a, e);
			a.Op(0x17); // Pop
		}
	}

	static int BinaryOp(const QString& op)
	{
		static const QHash<QString, int> ops = {
			{ "+", 0x47 }, { "-", 0x0B }, { "*", 0x0C }, { "/", 0x0D }, { "%", 0x3F },
			{ "&", 0x60 }, { "|", 0x61 }, { "^", 0x62 }, { "<<", 0x63 }, { ">>", 0x64 }, { ">>>", 0x65 } };
		return ops.value(op, -1);
	}

	// Assignment, compound assignment and ++/--. When needValue is set the new value stays on the stack.
	void Assign(Asm& a, const Expr& e, bool needValue)
	{
		const Expr& target = *e.a;
		QString op;
		if (e.kind == Expr::Update)
			op = e.str == "++" ? "+" : "-";
		else if (e.str != "=")
			op = e.str.left(e.str.size() - 1);

		auto value = [&]() {
			if (!op.isEmpty())
			{
				Expression(a, target);
				if (e.kind == Expr::Update) a.PushNum(1);
				else Expression(a, *e.b);
				a.Op(BinaryOp(op));
			}
			else
				Expression(a, *e.b);
			if (needValue) a.StoreReg(0);
		};

		if (target.kind == Expr::Ident)
		{
			a.PushStr(target.str);
			value();
			a.Op(0x1D); // SetVariable
		}
		else if (target.kind == Expr::Member)
		{
			Expression(a, *target.a);
			a.PushStr(target.str);
			value();
			a.Op(0x4F); // SetMember
		}
		else if (target.kind == Expr::Index)
		{
			Expression(a, *target.a);
			Expression(a, *target.b);
			value();
			a.Op(0x4F);
		}
		else
			throw CompileFailure{ e.line, "Invalid assignment target" };
		if (needValue)
			a.PushReg(0);
	}

	void Arguments(Asm& a, const std::vector<ExprP>& args)
	{
		for (auto it = args.rbegin(); it != args.rend(); ++it)
			Expression(a, **it);
		a.PushNum(double(args.size()));
	}

	void Expression(Asm& a, const Expr& e)
	{
		switch (e.kind)
		{
		case Expr::Num: a.PushNum(e.num); break;
		case Expr::Str: a.PushStr(e.str); break;
		case Expr::Bool: a.PushBool(e.num != 0); break;
		case Expr::Null: a.PushNull(); break;
		case Expr::Undef: a.PushUndef(); break;
		case Expr::This: a.PushStr("this"); a.Op(0x1C); break;
		case Expr::Ident: a.PushStr(e.str); a.Op(0x1C); break;
		case Expr::Member: Expression(a, *e.a); a.PushStr(e.str); a.Op(0x4E); break;
		case Expr::Index: Expression(a, *e.a); Expression(a, *e.b); a.Op(0x4E); break;
		case Expr::Function: DefineFunction(a, *e.fn); break;
		case Expr::Assign:
		case Expr::Update: Assign(a, e, true); break;
		case Expr::Object:
			for (size_t i = 0; i < e.list.size(); ++i)
			{
				a.PushStr(e.keys[int(i)]);
				Expression(a, *e.list[i]);
			}
			a.PushNum(double(e.list.size()));
			a.Op(0x43);
			break;
		case Expr::Array:
			for (auto it = e.list.rbegin(); it != e.list.rend(); ++it)
				Expression(a, **it);
			a.PushNum(double(e.list.size()));
			a.Op(0x42);
			break;
		case Expr::Call:
		{
			const Expr& callee = *e.a;
			// getTimer() and trace() are AS2 actions, not global functions: Scaleform reports
			// "'getTimer' is not a function" when they are called through CallFunction.
			if (callee.kind == Expr::Ident && callee.str == "getTimer" && e.list.empty())
			{
				a.Op(0x34); // GetTime
				break;
			}
			if (callee.kind == Expr::Ident && callee.str == "trace" && e.list.size() == 1)
			{
				Expression(a, *e.list[0]);
				a.Op(0x26); // Trace
				a.PushUndef();
				break;
			}
			Arguments(a, e.list);
			if (callee.kind == Expr::Ident)
			{
				a.PushStr(callee.str);
				a.Op(0x3D); // CallFunction
			}
			else if (callee.kind == Expr::Member)
			{
				Expression(a, *callee.a);
				a.PushStr(callee.str);
				a.Op(0x52); // CallMethod
			}
			else if (callee.kind == Expr::Index)
			{
				Expression(a, *callee.a);
				Expression(a, *callee.b);
				a.Op(0x52);
			}
			else
			{
				Expression(a, callee);
				a.PushUndef();
				a.Op(0x52);
			}
			break;
		}
		case Expr::New:
		{
			const Expr& callee = *e.a;
			Arguments(a, e.list);
			if (callee.kind == Expr::Ident)
			{
				a.PushStr(callee.str);
				a.Op(0x40); // NewObject
			}
			else if (callee.kind == Expr::Member)
			{
				Expression(a, *callee.a);
				a.PushStr(callee.str);
				a.Op(0x53); // NewMethod
			}
			else
				throw CompileFailure{ e.line, "Unsupported 'new' target" };
			break;
		}
		case Expr::Unary:
			if (e.str == "-") { a.PushNum(0); Expression(a, *e.a); a.Op(0x0B); }
			else if (e.str == "+") { Expression(a, *e.a); a.Op(0x4A); }
			else if (e.str == "!") { Expression(a, *e.a); a.Op(0x12); }
			else if (e.str == "~") { Expression(a, *e.a); a.PushNum(-1); a.Op(0x62); }
			else if (e.str == "typeof") { Expression(a, *e.a); a.Op(0x44); }
			else if (e.str == "void") { Expression(a, *e.a); a.Op(0x17); a.PushUndef(); }
			else if (e.str == "delete")
			{
				if (e.a->kind == Expr::Member) { Expression(a, *e.a->a); a.PushStr(e.a->str); a.Op(0x3A); }
				else if (e.a->kind == Expr::Index) { Expression(a, *e.a->a); Expression(a, *e.a->b); a.Op(0x3A); }
				else if (e.a->kind == Expr::Ident) { a.PushStr(e.a->str); a.Op(0x3B); }
				else a.PushBool(false);
			}
			break;
		case Expr::Logical:
		{
			const QString end = NewLabel();
			Expression(a, *e.a);
			a.Op(0x4C); // PushDuplicate
			if (e.str == "&&") a.Op(0x12);
			a.Jump(0x9D, end);
			a.Op(0x17);
			Expression(a, *e.b);
			a.Label(end);
			break;
		}
		case Expr::Cond:
		{
			const QString elseL = NewLabel(), end = NewLabel();
			Expression(a, *e.a);
			a.Op(0x12);
			a.Jump(0x9D, elseL);
			Expression(a, *e.b);
			a.Jump(0x99, end);
			a.Label(elseL);
			Expression(a, *e.c);
			a.Label(end);
			break;
		}
		case Expr::Binary:
		{
			const QString& op = e.str;
			if (op == ",")
			{
				Expression(a, *e.a);
				a.Op(0x17);
				Expression(a, *e.b);
				break;
			}
			Expression(a, *e.a);
			Expression(a, *e.b);
			if (op == "==") a.Op(0x49);
			else if (op == "!=") { a.Op(0x49); a.Op(0x12); }
			else if (op == "===") a.Op(0x66);
			else if (op == "!==") { a.Op(0x66); a.Op(0x12); }
			else if (op == "<") a.Op(0x48);
			else if (op == ">") a.Op(0x67);
			else if (op == "<=") { a.Op(0x67); a.Op(0x12); }
			else if (op == ">=") { a.Op(0x48); a.Op(0x12); }
			else if (op == "instanceof") a.Op(0x54);
			else
			{
				const int code = BinaryOp(op);
				if (code < 0)
					throw CompileFailure{ e.line, QString("Unsupported operator '%1'").arg(op) };
				a.Op(code);
			}
			break;
		}
		}
	}

	int m_label = 0;
	std::vector<std::pair<QString, QString>> m_loops; // break label, continue label
};
} // namespace

bool ScriptCompiler::Compile(const QString& source, const QString& sourceName, QByteArray& out, ScriptError& error)
{
	try
	{
		Parser parser(Lex(source));
		std::vector<StmtP> program = parser.Program();
		Asm a;
		CodeGen gen;
		gen.Body(a, program, true);
		out.append(a.Assemble());
		exported << parser.exported;
		return true;
	}
	catch (const CompileFailure& f)
	{
		error.source = sourceName;
		error.line = f.line;
		error.message = f.message;
		return false;
	}
}

} // namespace HtmlToSwf
