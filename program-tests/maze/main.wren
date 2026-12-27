import "io" for Stderr
import "os" for Process
import "./maze" for Maze

Maze.move()
if (Maze.canMove()) {
  Maze.turnLeft()
} else {
  Maze.turnRight()
}

System.print("finished")
Stderr.print("a note")
Process.exit(3)
