# Test type conversion intrinsics: bool(), int(), float(), str()

# bool() conversion
<: bool(1)
<: "\n"
<: bool(0)
<: "\n"
<: bool(3.14)
<: "\n"
<: bool(0.0)
<: "\n"
<: bool("hello")
<: "\n"
<: bool("")
<: "\n"
<: bool(true)
<: "\n"
<: bool(false)
<: "\n"
<: bool(void)
<: "\n"

# int() conversion
<: int(3.14)
<: "\n"
<: int(-2.7)
<: "\n"
<: int(42)
<: "\n"
<: int(true)
<: "\n"
<: int(false)
<: "\n"
<: int("123")
<: "\n"
<: int("-456")
<: "\n"

# float() conversion
<: float(42)
<: "\n"
<: float(3)
<: "\n"
<: float(true)
<: "\n"
<: float(false)
<: "\n"
<: float("3.14")
<: "\n"
<: float("-2.5")
<: "\n"
<: float(3.14)
<: "\n"

# str() conversion
<: str(42)
<: "\n"
<: str(3.14)
<: "\n"
<: str(true)
<: "\n"
<: str(false)
<: "\n"
<: str("hello")
<: "\n"
<: str(void)