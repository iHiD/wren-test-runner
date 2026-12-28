import "../maze/maze" for Maze

var walk = Fn.new { |steps|
  for (step in 1..steps) {
    Maze.move()
  }
  return steps
}

var total = walk.call(2)
var clear = Maze.canMove() && Maze.canMove()
System.print(total)
