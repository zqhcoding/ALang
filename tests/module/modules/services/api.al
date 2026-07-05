#!al
# API service module

BASE_URL = "https://api.example.com"

function Get(endpoint) {
  return BASE_URL + endpoint
}

function Post(endpoint, data) {
  return BASE_URL + endpoint + "?" + data
}