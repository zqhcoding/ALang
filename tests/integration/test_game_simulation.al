#!al
# Test game simulation as comprehensive example

class Player {
  name = "Unknown"
  health = 100
  level = 1
  xp = 0
  gold = 0

  function is_alive() {
    return this.health > 0
  }

  function take_damage(amount) {
    this.health = this.health - amount
    if this.health < 0 {
      this.health = 0
    }
    <: %"    {this.name} takes {amount} damage, health={this.health}\n"
    return this
  }

  function heal(amount) {
    this.health = this.health + amount
    if this.health > 100 {
      this.health = 100
    }
    <: %"    {this.name} heals {amount}, health={this.health}\n"
    return this
  }

  function gain_xp(amount) {
    this.xp = this.xp + amount
    # Level up every 100 XP
    if this.xp >= this.level * 100 {
      this.level = this.level + 1
      this.xp = 0
      <: %"    {this.name} LEVEL UP! Now level {this.level}\n"
    }
    return this
  }

  function gain_gold(amount) {
    this.gold = this.gold + amount
    return this
  }

  function status() {
    <: %"    {this.name}: HP={this.health}, LV={this.level}, XP={this.xp}, Gold={this.gold}\n"
  }
}

class Enemy {
  name = "Monster"
  health = 50
  damage = 10
  xp_reward = 20
  gold_reward = 10

  function is_alive() {
    return this.health > 0
  }

  function take_damage(amount) {
    this.health = this.health - amount
    if this.health < 0 {
      this.health = 0
    }
    <: %"    {this.name} takes {amount} damage, health={this.health}\n"
  }
}

function battle(player, enemy) {
  <: %"  Battle: {player.name} vs {enemy.name}\n"

  round = 1
  while player.is_alive() && enemy.is_alive() {
    <: %"    Round {round}\n"

    # Player attacks enemy
    player_damage = 10 + player.level * 2
    enemy.take_damage(player_damage)

    # Enemy attacks player (if alive)
    if enemy.is_alive() {
      player.take_damage(enemy.damage)
    }

    round = round + 1
  }

  if player.is_alive() {
    <: %"    {player.name} wins!\n"
    player.gain_xp(enemy.xp_reward)
    player.gain_gold(enemy.gold_reward)
  } else {
    <: %"    {player.name} defeated!\n"
  }
}

function test_player_creation() {
  <: "Test player creation:\n"

  hero = Player()
  hero.name = "Hero"
  hero.status()

  <: "  PASS: player creation\n"
}

function test_player_damage() {
  <: "\nTest player damage:\n"

  hero = Player()
  hero.name = "Hero"
  hero.take_damage(30)
  hero.status()

  assert(hero.health == 70)
  if hero.health == 70 {
    <: "  PASS: player damage\n"
  }
}

function test_player_healing() {
  <: "\nTest player healing:\n"

  hero = Player()
  hero.name = "Hero"
  hero.take_damage(50)
  hero.heal(20)
  hero.status()

  assert(hero.health == 70)
  if hero.health == 70 {
    <: "  PASS: player healing\n"
  }
}

function test_level_up() {
  <: "\nTest level up:\n"

  hero = Player()
  hero.name = "Hero"

  # Gain enough XP to level up
  hero.gain_xp(100)
  hero.status()

  assert(hero.level == 2)
  if hero.level == 2 {
    <: "  PASS: level up\n"
  }
}

function test_battle() {
  <: "\nTest battle:\n"

  hero = Player()
  hero.name = "Hero"

  goblin = Enemy()
  goblin.name = "Goblin"
  goblin.health = 30
  goblin.damage = 5

  battle(hero, goblin)
  hero.status()

  <: "  PASS: battle\n"
}

function test_multiple_battles() {
  <: "\nTest multiple battles:\n"

  hero = Player()
  hero.name = "Hero"

  <: "  Fighting multiple enemies...\n"

  # First enemy
  goblin1 = Enemy()
  goblin1.name = "Goblin1"
  goblin1.health = 20
  battle(hero, goblin1)

  # Heal between battles
  hero.heal(50)

  # Second enemy
  goblin2 = Enemy()
  goblin2.name = "Goblin2"
  goblin2.health = 30
  battle(hero, goblin2)

  hero.status()

  <: "  PASS: multiple battles\n"
}

function test_gold_system() {
  <: "\nTest gold system:\n"

  hero = Player()
  hero.name = "Hero"
  hero.gain_gold(50)
  hero.gain_gold(25)
  <: %"  total gold: {hero.gold}\n"

  assert(hero.gold == 75)
  if hero.gold == 75 {
    <: "  PASS: gold system\n"
  }
}

<: "=== Game Simulation Integration Tests ===\n"
test_player_creation()
test_player_damage()
test_player_healing()
test_level_up()
test_battle()
test_multiple_battles()
test_gold_system()
<: "\n=== All Tests Completed ===\n"