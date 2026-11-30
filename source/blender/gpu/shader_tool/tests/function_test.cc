/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: Apache-2.0 */

#include "shader_tool_testing.hh"

namespace blender::gpu::tests {

using namespace shader::parser;
using namespace shader;
using namespace std;

TEST(shader_tool, StructMethods)
{
  {
    string input = R"(
class S {
 private:
  int member;
  int this_member;

 public:
  static S construct()
  {
    S a;
    a.member = 0;
    a.this_member = 0;
    return a;
  }

  int another_member;

  S function(int i)
  {
    this->member = i;
    this_member++;
    return *this;
  }

  int size() const
  {
    return this->member;
  }
};

void main()
{
  S s = S::construct();
  f.f();
  f(0).f();
  f().f();
  l.o.t();
  l.o(0).t();
  l.o().t();
  l[0].o();
  l.o[0].t();
  l.o().t[0];
}
)";
    string expect = R"(
struct S {

  int member;
  int this_member;
#line 16
  int another_member;
#line 29
};


#ifndef GPU_METAL
S S_ctor_();
S S_construct();
S _function(_ref(S ,this_), int i);
int _size(const S this_);
#endif
#line 2
                 S S_ctor_() {S r;r.member=0;r.this_member=0;r.another_member=0;return r;}
#line 8
         S S_construct()
  {
    S a;
    a.member = 0;
    a.this_member = 0;
    return a;
  }
#line 18
  S _function(_ref(S ,this_), int i)
  {
    this_.member = i;
    this_.this_member++;
    return this_;
  }

  int _size(const S this_)
  {
    return this_.member;
  }


void main()
{
  S s = S_construct();
  _f(f);
  _f(f(0));
  _f(f());
  _t(l.o);
  _t(_o(l, 0));
  _t(_o(l));
  _o(l[0]);
  _t(l.o[0]);
  _o(l).t[0];
}
)";
    auto [output, _, error] = process_test_string(input);
    EXPECT_EQ(output, expect);
    EXPECT_EQ(error, "");
  }
  {
    string input = R"(
struct A {
  int a;
  uint b;
  float fn1() { return a; }
  float fn2() { int fn2; return fn1(); }
  static float fn3() { int a; return a; }
};
)";
    string expect = R"(
struct A {
  int a;
  uint b;
#line 8
};

#ifndef GPU_METAL
A A_ctor_();
float _fn1(_ref(A ,this_));
float _fn2(_ref(A ,this_));
float A_fn3();
#endif
#line 2
                 A A_ctor_() {A r;r.a=0;r.b=0u;return r;}


  float _fn1(_ref(A ,this_)) { return this_.a; }
  float _fn2(_ref(A ,this_)) { int fn2; return _fn1(this_); }
         float A_fn3() { int a; return a; }

)";
    auto [output, _, error] = process_test_string(input);
    EXPECT_EQ(output, expect);
    EXPECT_EQ(error, "");
  }
  {
    string input = R"(
struct A {
  int a;
  float fn1(int a) { return a; }
};
)";
    auto [output, _, error] = process_test_string(input);
    EXPECT_EQ(error, "Class member shadowing.");
  }
  {
    string input = R"(
struct A {
  int a;
  float fn1() { int a; return a; }
};
)";
    auto [output, _, error] = process_test_string(input);
    EXPECT_EQ(error, "Class member shadowing.");
  }
  {
    string input = R"(
class S {
  int xzwy() const
  {
  }
};
)";
    auto [output, _, error] = process_test_string(input);
    EXPECT_EQ(error, "Method name matching swizzles accessor are forbidden.");
  }
}

TEST(shader_tool, VirtualMethods)
{
  const string base = R"(
struct A {
  virtual int foo() = 0;
  virtual void baz() {}
  virtual void bzz() {}
  void buz() {}
};

struct B : A {
  int foo()
  {
    return 0;
  }
  virtual void test() final {}
};

struct C : B {
  int foo()
  {
    return 0;
  }
  void bzz() final {}
  void buz() {}
};
)";
  {
    string input = base + R"(void f(A &a) { a.foo(); })";
    auto [output, _, error] = process_test_string(input, Language::BSL);
    EXPECT_EQ(error,
              "Call to virtual function 'foo' is not allowed, manually call the final "
              "override instead");
  }
  {
    string input = base + R"(void f(A &a) { a.baz(); })";
    auto [output, _, error] = process_test_string(input, Language::BSL);
    EXPECT_EQ(error, "");
  }
  {
    string input = base + R"(void f(A &a) { a.bzz(); })";
    auto [output, _, error] = process_test_string(input, Language::BSL);
    EXPECT_EQ(error,
              "Call to virtual function 'bzz' is not allowed, manually call the final "
              "override instead");
  }
  {
    string input = base + R"(void f(A &a) { a.buz(); })";
    auto [output, _, error] = process_test_string(input, Language::BSL);
    EXPECT_EQ(error, "");
  }
  {
    string input = base + R"(void f(B &b) { b.foo(); })";
    auto [output, _, error] = process_test_string(input, Language::BSL);
    EXPECT_EQ(
        error,
        "Call to virtual function 'foo' is not allowed, manually call the final override instead");
  }
  {
    string input = base + R"(void f(B &b) { b.baz(); })";
    auto [output, _, error] = process_test_string(input, Language::BSL);
    EXPECT_EQ(error, "");
  }
  {
    string input = base + R"(void f(B &b) { b.bzz(); })";
    auto [output, _, error] = process_test_string(input, Language::BSL);
    EXPECT_EQ(
        error,
        "Call to virtual function 'bzz' is not allowed, manually call the final override instead");
  }
  {
    string input = base + R"(void f(B &b) { b.buz(); })";
    auto [output, _, error] = process_test_string(input, Language::BSL);
    EXPECT_EQ(error, "");
  }
  {
    string input = base + R"(void f(B &b) { b.test(); })";
    auto [output, _, error] = process_test_string(input, Language::BSL);
    EXPECT_EQ(error, "");
  }
  {
    string input = base + R"(void f(B &b) { b.baz(); })";
    auto [output, _, error] = process_test_string(input, Language::BSL);
    EXPECT_EQ(error, "");
  }
  {
    string input = base + R"(
void f(C &c) {
  c.foo();
  c.baz();
  c.bzz();
  c.buz();
  c.test();
})";
    string expect = R"(
struct A {
  int _pad;
#line 7
};
#line 2
A A_ctor_() {A r;r._pad=0;return r;}

#ifndef GPU_METAL
        void _baz(A this_);
void _buz(A this_);
#endif
#line 4
          void _baz(A this_) {
#line 4
                      }

  void _buz(A this_) {
#line 6
              }


struct B {
  int _pad;
#line 15
};
#line 9
B B_ctor_() {B r;r._pad=0;return r;}

#ifndef GPU_METAL
        void _test(B this_)      ;
#endif
          void _test(B this_)       {
#line 14
                             }


struct C {
  int _pad;
#line 24
};
#line 17
C C_ctor_() {C r;r._pad=0;return r;}

#ifndef GPU_METAL
int _foo(C this_);
void _bzz(C this_)      ;
void _buz(C this_);
#endif
#line 18
  int _foo(C this_)
  {
    return 0;
  }
  void _bzz(C this_)       {
#line 22
                    }
  void _buz(C this_) {
#line 23
              }


void f(C  c) {
  _foo(c);
  _baz(A_ctor_());
  _bzz(c);
  _buz(c);
  _test(B_ctor_());
})";
    auto [output, _, error] = process_test_string(input, Language::BSL);
    EXPECT_EQ(output, expect);
    EXPECT_EQ(error, "");
  }

  {
    string input = R"(
struct A {
  virtual int foo() = 0;
};

int A::foo()
{
  return 0;
}
)";
    auto [output, _, error] = process_test_string(input, Language::BSL);
    EXPECT_EQ(error, "Pure virtual function with body are not supported");
  }
  {
    string input = R"(
struct A {
  virtual int foo() = 0;
};

void g(A &a)
{
  a.foo();
}
)";
    auto [output, _, error] = process_test_string(input, Language::BSL);
    EXPECT_EQ(
        error,
        "Call to virtual function 'foo' is not allowed, manually call the final override instead");
  }
  {
    string input = R"(
struct A {
  [[force_inline]] virtual int f()
  {
    return 0;
  }

  int g()
  {
    int x = f();
    return x;
  }
};

struct B : A {
  int f() override
  {
    return 1;
  }
};
)";
    auto [output, _, error] = process_test_string(input, Language::BSL);
    EXPECT_EQ(
        error,
        "Call to virtual function 'f' is not allowed, manually call the final override instead");
  }
}

TEST(shader_tool, DefaultArguments)
{
  {
    string input = R"(
int func(int a, int b = 0)
{
  return a + b;
}
)";
    string expect = R"(
int func(int a, int b    )
{
  return a + b;
}
#line 2
int func(int a)
{
#line 2
  return func(a, 0);
}


)";
    auto [output, _, error] = process_test_string(input);
    EXPECT_EQ(output, expect);
    EXPECT_EQ(error, "");
  }
  {
    string input = R"(
int func(int a = 0, const int b = 0)
{
  return a + b;
}
)";
    string expect = R"(
int func(int a    , const int b    )
{
  return a + b;
}
#line 2
int func(int a)
{
#line 2
  return func(a, 0);
}
#line 2
int func()
{
#line 2
  return func(0);
}


)";
    auto [output, _, error] = process_test_string(input);
    EXPECT_EQ(output, expect);
    EXPECT_EQ(error, "");
  }
  {
    string input = R"(
int2 func(int2 a = int2(0, 0)) {
  return a;
}
)";
    string expect = R"(
int2 func(int2 a             ) {
  return a;
}
#line 2
int2 func()
{
#line 2
  return func(int2(0, 0));
}

)";
    auto [output, _, error] = process_test_string(input);
    EXPECT_EQ(output, expect);
    EXPECT_EQ(error, "");
  }
  {
    string input = R"(
void func(int a = 0) {
  a;
}
)";
    string expect = R"(
void func(int a    ) {
  a;
}
#line 2
void func()
{
#line 2
  func(0);
}

)";
    auto [output, _, error] = process_test_string(input);
    EXPECT_EQ(output, expect);
    EXPECT_EQ(error, "");
  }

  {
    string input = R"(
int func(int a, int b = 0)
{
  return a + b;
}

void f()
{
  func(1);
  func(1, 1);
}
)";
    string expect = R"(
int func(int a, int b    )
{
  return a + b;
}

void f()
{
  func(1, 0);
  func(1, 1);
}
)";
    auto [output, _, error] = process_test_string(input, Language::BSL);
    EXPECT_EQ(output, expect);
    EXPECT_EQ(error, "");
  }
  {
    string input = R"(
int func(int a = 0, const int b = 2)
{
  return a + b;
}

void f()
{
  func();
  func(1);
  func(1, 1);
}
)";
    string expect = R"(
int func(int a    , const int b    )
{
  return a + b;
}

void f()
{
  func(0, 2);
  func(1, 2);
  func(1, 1);
}
)";
    auto [output, _, error] = process_test_string(input, Language::BSL);
    EXPECT_EQ(output, expect);
    EXPECT_EQ(error, "");
  }
  {
    string input = R"(
void f(int a, int b = 2);
void f(int a = 2, int b) {}
void g()
{
  f();
  f(1);
  f(1, 1);
}
)";
    string expect = R"(

#ifndef GPU_METAL
#line 3
void f(int a    , int b);
#endif
#line 3
void f(int a    , int b) {
#line 3
                          }
void g()
{
  f(2, 2);
  f(1, 2);
  f(1, 1);
}
)";
    auto [output, _, error] = process_test_string(input, Language::BSL);
    EXPECT_EQ(output, expect);
    EXPECT_EQ(error, "");
  }
}

TEST(shader_tool, FunctionOverloads)
{
  /* Disabled until BSL 5.3 is default. */
  if (false) {
    string input = R"(struct A {};
void f() {}
void f(int a) {}
void f(int a, float b) {}
void f(float2 a, float b) {}
void f(float a) {}
void func()
{
  int a;
  float b;
  float2 c;
  A d;
  f();
  f(a);
  f(a, b);
  f(c, b);
  f(c + 1 * 0.5f, b);
}
)";

    string expect = R"(struct A {int _pad;
#line 1
          };
#line 1
A A_ctor_() {A r;r._pad=0;return r;}
void f() {
#line 2
          }
void f3(int a) {
#line 3
               }
void f4(int a, float b) {
#line 4
                        }
void f5(float2 a, float b) {
#line 5
                           }
void f6(float a) {
#line 6
                 }
void func()
{
  int a;
  float b;
  float2 c;
  A d;
  f();
  f3(a);
  f4(a, b);
  f5(c, b);
  f5(c + 1 * 0.5f, b);
}
)";
    auto [output, _, error] = process_test_string(input, shader::Language::BSL);
    EXPECT_EQ(output, expect);
    EXPECT_EQ(error, "");
  }
  {
    string input = R"(
void f(int a){}
void f(int a){}
)";
    auto [output, _, error] = process_test_string(input, shader::Language::BSL);
    EXPECT_EQ(error, "Redefinition of function 'f'");
  }
  {
    string input = R"(
void f(int a){}
void f(const int a){}
)";
    auto [output, _, error] = process_test_string(input, shader::Language::BSL);
    EXPECT_EQ(error, "Redefinition of function 'f'");
  }
  {
    string input = R"(
void f(int a){}
void f(int &a){}
)";
    auto [output, _, error] = process_test_string(input, shader::Language::BSL);
    EXPECT_EQ(error, "Redefinition of function 'f'");
  }
  {
    string input = R"(
void f(int a){}
void f(const int &a){}
)";
    auto [output, _, error] = process_test_string(input, shader::Language::BSL);
    EXPECT_EQ(error, "Redefinition of function 'f'");
  }
  {
    string input = R"(
void f(int a){}
void f(const int &a[2]){}
)";
    auto [output, _, error] = process_test_string(input, shader::Language::BSL);
    EXPECT_EQ(error, "Redefinition of function 'f'");
  }
  {
    string input = R"(
template<typename T> T f() { return T(0); }
template float f<float>();
void f() {}
)";
    auto [output, _, error] = process_test_string(input, shader::Language::BSL);
    EXPECT_EQ(error, "");
  }
  {
    string input = R"(
template<typename T> T f(int a) { return T(a); }
template float f<float>(int);
template int f<int>(int);
void f(int a) {}
)";
    auto [output, _, error] = process_test_string(input, shader::Language::BSL);
    EXPECT_EQ(error, "");
  }
  {
    string input = R"(
template<typename T> T f() { return T(0); }
template float f<float>();
template float f<float>();
)";
    auto [output, _, error] = process_test_string(input, shader::Language::BSL);
    EXPECT_EQ(error, "Redefinition of function 'f<float>'");
  }
  {
    string input = R"(
template<typename T> T f() { return T(0); }
template float f<float>();
template float f<float>();
void f(int a) {}
)";
    auto [output, _, error] = process_test_string(input, shader::Language::BSL);
    EXPECT_EQ(error, "Redefinition of function 'f<float>'");
  }
  {
    string input = R"(
template<typename T> T f(T a) { return a; }
float f(float a) { return a; }
template float f<float>(float);
)";
    auto [output, _, error] = process_test_string(input, shader::Language::BSL);
    EXPECT_EQ(error, "Redefinition of function 'f<float>'");
  }
  {
    /* Method template hiding a base class method is not a redefinition. */
    string input = R"(
struct B { float x; float f(float a) { return a; } };
struct D : B { template<typename T> T f(T a) { return a; } };
template float D::f<float>(float);
)";
    auto [output, _, error] = process_test_string(input, shader::Language::BSL);
    EXPECT_EQ(error, "");
  }
  {
    /* Template instances must not be bound to a plain prototype with the same signature. */
    string input = R"(
template<typename T> T f() { return T(0); }
float f();
template<> float f<float>() { return 1.0f; }
)";
    auto [output, _, error] = process_test_string(input, shader::Language::BSL);
    EXPECT_EQ(error, "");
  }
  {
    string input = R"(
template<typename T> float g(int a) { return float(a); }
float g(int a);
template float g<float>(int);
template float g<int>(int);
)";
    auto [output, _, error] = process_test_string(input, shader::Language::BSL);
    EXPECT_EQ(error, "");
  }
}

TEST(shader_tool, ForwardDecl)
{
  {
    string input = R"(
void f(int);
void f(float) {}
void f(int) {}
)";
    string expect = R"(

#ifndef GPU_METAL
void f(int _0);
#endif
#line 3
void f(float _0) {
#line 3
                  }
void f(int _0) {
#line 4
                }
)";
    auto [output, _, error] = process_test_string(input, shader::Language::BSL);
    EXPECT_EQ(output, expect);
    EXPECT_EQ(error, "");
  }
  {
    string input = R"(
struct A {
  void f(int);
  void f(float) {}
};
void A::f(int) {}
)";
    string expect = R"(
struct A {
  int _pad;

};
#line 2
A A_ctor_() {A r;r._pad=0;return r;}

#ifndef GPU_METAL
void _f(A this_, int _0);
void _f(A this_, float _0);
#endif
#line 4
  void _f(A this_, float _0) {
#line 4
                    }

void _f(A this_, int _0) {
#line 6
                   }
)";
    auto [output, _, error] = process_test_string(input, shader::Language::BSL);
    EXPECT_EQ(output, expect);
    EXPECT_EQ(error, "");
  }
  {
    string input = R"(
struct A {
  static int s(int x);
};
int A::s(int x) { return x; }
int f() { return A::s(1); }
)";
    string expect = R"(
struct A {
  int _pad;
};
#line 2
A A_ctor_() {A r;r._pad=0;return r;}

#ifndef GPU_METAL
int A_s(int x);
#endif
#line 5
int A_s(int x) {  return x; }
int f() { return A_s(1);  }
)";
    auto [output, _, error] = process_test_string(input, shader::Language::BSL);
    EXPECT_EQ(output, expect);
    EXPECT_EQ(error, "");
  }
  {
    string input = R"(
namespace ns {
void f(int a);
}
void ns::f(int a) {}
void g() { ns::f(1); }
)";
    string expect = R"(


#ifndef GPU_METAL
void ns_f(int a);
#endif
#line 5
void ns_f(int a) { }
void g() { ns_f(1);  }
)";
    auto [output, _, error] = process_test_string(input, shader::Language::BSL);
    EXPECT_EQ(output, expect);
    EXPECT_EQ(error, "");
  }
  {
    string input = R"(
namespace x::y {
void f(int a);
}
void x::y::f(int a) {}
void g() { x::y::f(1); }
)";
    string expect = R"(


#ifndef GPU_METAL
void x_y_f(int a);
#endif
#line 5
void x_y_f(int a) {  }
void g() { x_y_f(1);   }
)";
    auto [output, _, error] = process_test_string(input, shader::Language::BSL);
    EXPECT_EQ(output, expect);
    EXPECT_EQ(error, "");
  }
}

}  // namespace blender::gpu::tests
