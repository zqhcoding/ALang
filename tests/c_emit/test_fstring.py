# F-string test cases for C emitter

def test_fstring_simple():
    """Test simple f-string with single variable"""
    return 'name = "Alice"\n<: f"Hello {name}"', "Hello Alice"

def test_fstring_multiple():
    """Test f-string with multiple variables"""
    return 'x = 10\ny = 20\n<: f"x={x}, y={y}"', "x=10, y=20"

def test_fstring_expression():
    """Test f-string with expression"""
    return 'a = 5\nb = 3\n<: f"a+b={a+b}"', "a+b=8"

def test_fstring_function():
    """Test f-string with function call"""
    return 'function double(n) {\n  return n * 2\n}\nval = 7\n<: f"double({val})={double(val)}"', "double(7)=14"

def test_fstring_class():
    """Test f-string with class attribute"""
    return 'class Point(x, y) {\n  function Point(a, b) {\n    this.x = a\n    this.y = b\n  }\n}\np = Point(3, 5)\n<: f"Point({p.x},{p.y})"', "Point(3,5)"

def test_fstring_string_var():
    """Test f-string with string variable"""
    return 's = "World"\n<: f"Hello {s}"', "Hello World"

# Test registry
TESTS = [
    ("fstring_simple", test_fstring_simple()),
    ("fstring_multiple", test_fstring_multiple()),
    ("fstring_expression", test_fstring_expression()),
    ("fstring_function", test_fstring_function()),
    ("fstring_class", test_fstring_class()),
    ("fstring_string_var", test_fstring_string_var()),
]