#!alang
# Test: Simple Game Logic Simulation

# Player status
function create_player(name, health, level) {
  print("Creating player:")
  print(name)
  print("Health:")
  print(health)
  print("Level:")
  print(level)
  return name
}

# Calculate damage based on level
function calculate_damage(base_damage, level) {
  return base_damage + level * 2
}

# Check if player survives attack
function survive_attack(health, damage) {
  remaining = health - damage
  if remaining <= 0 {
    print("Player defeated!")
    return 0
  }
  print("Remaining health:")
  print(remaining)
  return remaining
}

# Calculate experience reward
function calculate_exp(level, difficulty) {
  base_exp = level * difficulty * 10
  bonus = level + difficulty
  return base_exp + bonus
}

# Level up check
function check_level_up(current_level, total_exp) {
  threshold = current_level * 100
  if total_exp >= threshold {
    print("Level up!")
    new_level = current_level + 1
    print(new_level)
    return new_level
  }
  print("Not enough experience")
  return current_level
}

# Simulate a battle
function simulate_battle(player_level, enemy_level) {
  print("=== Battle Start ===")
  print("Player level:")
  print(player_level)
  print("Enemy level:")
  print(enemy_level)

  # Calculate damage
  player_damage = calculate_damage(10, player_level)
  enemy_damage = calculate_damage(8, enemy_level)

  print("Player damage:")
  print(player_damage)
  print("Enemy damage:")
  print(enemy_damage)

  # Calculate reward
  exp_reward = calculate_exp(player_level, enemy_level)
  print("Experience reward:")
  print(exp_reward)

  print("=== Battle End ===")
  return exp_reward
}

# Main game simulation
print("=== Game Simulation ===")

# Create player
player = create_player("Hero", 100, 5)

# Simulate battles
exp1 = simulate_battle(5, 3)
exp2 = simulate_battle(5, 5)
exp3 = simulate_battle(5, 7)

# Total experience
total_exp = exp1 + exp2 + exp3
print("Total experience:")
print(total_exp)

# Check level up
new_level = check_level_up(5, total_exp)

# Attack simulation
survive_attack(100, 30)
survive_attack(70, 50)

print("=== Simulation Complete ===")