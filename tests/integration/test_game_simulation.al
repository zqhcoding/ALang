#!al
# Test game simulation as comprehensive example

class Player {
  name = "Unknown"
  health = 100
  level = 1
  xp = 0
  gold = 0

  function IsAlive() {
    return this.health > 0
  }

  function TakeDamage(amount) {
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

  function GainXp(amount) {
    this.xp = this.xp + amount
    # Level up every 100 XP
    if this.xp >= this.level * 100 {
      this.level = this.level + 1
      this.xp = 0
      <: %"    {this.name} LEVEL UP! Now level {this.level}\n"
    }
    return this
  }

  function GainGold(amount) {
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
  XpReward = 20
  GoldReward = 10

  function IsAlive() {
    return this.health > 0
  }

  function TakeDamage(amount) {
    this.health = this.health - amount
    if this.health < 0 {
      this.health = 0
    }
    <: %"    {this.name} takes {amount} damage, health={this.health}\n"
  }
}

function Battle(player, enemy) {
  <: %"  Battle: {player.name} vs {enemy.name}\n"

  round = 1
  while player.IsAlive() && enemy.IsAlive() {
    <: %"    Round {round}\n"

    # Player attacks enemy
    playerDamage = 10 + player.level * 2
    enemy.TakeDamage(playerDamage)

    # Enemy attacks player (if alive)
    if enemy.IsAlive() {
      player.TakeDamage(enemy.damage)
    }

    round = round + 1
  }

  if player.IsAlive() {
    <: %"    {player.name} wins!\n"
    player.GainXp(enemy.XpReward)
    player.GainGold(enemy.GoldReward)
  } else {
    <: %"    {player.name} defeated!\n"
  }
}

function TestPlayerCreation() {
  <: "Test player creation:\n"

  hero = Player()
  hero.name = "Hero"
  hero.status()

  <: "  PASS: player creation\n"
}

function TestPlayerDamage() {
  <: "\nTest player damage:\n"

  hero = Player()
  hero.name = "Hero"
  hero.TakeDamage(30)
  hero.status()

  assert(hero.health == 70)
  if hero.health == 70 {
    <: "  PASS: player damage\n"
  }
}

function TestPlayerHealing() {
  <: "\nTest player healing:\n"

  hero = Player()
  hero.name = "Hero"
  hero.TakeDamage(50)
  hero.heal(20)
  hero.status()

  assert(hero.health == 70)
  if hero.health == 70 {
    <: "  PASS: player healing\n"
  }
}

function TestLevelUp() {
  <: "\nTest level up:\n"

  hero = Player()
  hero.name = "Hero"

  # Gain enough XP to level up
  hero.GainXp(100)
  hero.status()

  assert(hero.level == 2)
  if hero.level == 2 {
    <: "  PASS: level up\n"
  }
}

function TestBattle() {
  <: "\nTest battle:\n"

  hero = Player()
  hero.name = "Hero"

  goblin = Enemy()
  goblin.name = "Goblin"
  goblin.health = 30
  goblin.damage = 5

  Battle(hero, goblin)
  hero.status()

  <: "  PASS: battle\n"
}

function TestMultipleBattles() {
  <: "\nTest multiple battles:\n"

  hero = Player()
  hero.name = "Hero"

  <: "  Fighting multiple enemies...\n"

  # First enemy
  goblin1 = Enemy()
  goblin1.name = "Goblin1"
  goblin1.health = 20
  Battle(hero, goblin1)

  # Heal between battles
  hero.heal(50)

  # Second enemy
  goblin2 = Enemy()
  goblin2.name = "Goblin2"
  goblin2.health = 30
  Battle(hero, goblin2)

  hero.status()

  <: "  PASS: multiple battles\n"
}

function TestGoldSystem() {
  <: "\nTest gold system:\n"

  hero = Player()
  hero.name = "Hero"
  hero.GainGold(50)
  hero.GainGold(25)
  <: %"  total gold: {hero.gold}\n"

  assert(hero.gold == 75)
  if hero.gold == 75 {
    <: "  PASS: gold system\n"
  }
}

<: "=== Game Simulation Integration Tests ===\n"
TestPlayerCreation()
TestPlayerDamage()
TestPlayerHealing()
TestLevelUp()
TestBattle()
TestMultipleBattles()
TestGoldSystem()
<: "\n=== All Tests Completed ===\n"