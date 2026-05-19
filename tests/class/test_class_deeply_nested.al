#!al
# Test deeply nested class structures

class Level1 {
  val1 = 1

  class Level2 {
    val2 = 2

    class Level3 {
      val3 = 3

      class Level4 {
        val4 = 4
      }

      function create_l4() {
        return Level4()
      }
    }

    function create_l3() {
      return Level3()
    }
  }

  function create_l2() {
    return Level2()
  }
}

function test_deeply_nested() {
  <: "Test deeply nested class:\n"

  l1 = Level1()
  <: f"  Level1.val1 = {l1.val1}\n"

  l2 = l1.create_l2()
  <: f"  Level2.val2 = {l2.val2}\n"

  l3 = l2.create_l3()
  <: f"  Level3.val3 = {l3.val3}\n"

  l4 = l3.create_l4()
  <: f"  Level4.val4 = {l4.val4}\n"

  <: "  PASS: deeply nested class\n"
}

test_deeply_nested()