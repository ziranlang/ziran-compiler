package main

import "fmt"

type Score int
type Points = Score
type Position struct {
	X int `json:"x"`
}
type Player struct {
	Position
	Name  string
	Level Points
}

func main() {
	p := Player{Position: Position{X: 7}, Name: "Ada", Level: Score(3)}
	nums := [4]int{1, 2, 3, 4}
	part := nums[1:3]
	scores := []int{p.Position.X, int(p.Level), part[1]}
	total := 0
	for i, n := range scores {
		total += i * n
	}
	lookup := map[string]int{"a": total, "b": 7}
	fmt.Println(p.Name, len(scores), lookup["a"], part[0])
}
