import "../maze/maze" for Maze

class Greeter {
  static greet(name) {
    return name.shout
  }
}

Maze.move()
Greeter.greet("bob")
