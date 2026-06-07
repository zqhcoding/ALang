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

      function CreateL4() {
        return Level4()
      }
    }

    function CreateL3() {
      return Level3()
    }
  }

  function CreateL2() {
    return Level2()
  }
}

function TestDeeplyNested() {
  <: "Test deeply nested class:\n"

  l1 = Level1()
  <: %"  Level1.val1 = {l1.val1}\n"

  l2 = l1.CreateL2()
  <: %"  Level2.val2 = {l2.val2}\n"

  l3 = l2.CreateL3()
  <: %"  Level3.val3 = {l3.val3}\n"

  l4 = l3.CreateL4()
  <: %"  Level4.val4 = {l4.val4}\n"

  <: "  PASS: deeply nested class\n"
}

TestDeeplyNested()