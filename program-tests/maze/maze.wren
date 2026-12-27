import "./interop" for Interop

class Maze {
  static move() {
    Interop.exec("move", [])
  }

  static turnLeft() {
    Interop.exec("turn_left", [])
  }

  static turnRight() {
    Interop.exec("turn_right", [])
  }

  static canMove() {
    return Interop.exec("can_move", []) == "true"
  }
}
