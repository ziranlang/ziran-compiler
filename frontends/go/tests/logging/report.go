package main

import (
	"log"
	"os"
)

func report(message string) {
	log.SetOutput(os.Stdout)
	log.SetFlags(log.Llongfile)
	log.Output(2, message)
	log.SetFlags(log.Lshortfile)
	log.Print("from helper")
}
