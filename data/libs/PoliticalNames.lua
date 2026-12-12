-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

--
-- PoliticalNames: Append-only integer-indexed political identity & trait registry.
--
-- Strictly append-only across patches so saved integer indices never shift.
-- Pure Lua 5.2.2 compatible (no bitwise operators or integer division '//').
--

local okRand, Rand = pcall(require, 'Rand')

local PoliticalNames = {}

PoliticalNames.NAME_REGISTRY_VERSION = 1

-- Strictly append-only male first names (400 entries)
PoliticalNames.FIRST_NAMES_M = {
	"Aaron", "Abel", "Abraham", "Adam", "Adrian", "Aidan", "Alan", "Albert", "Alec", "Alexander",
	"Alfred", "Alonzo", "Anders", "Andre", "Andrew", "Anton", "Arthur", "Asher", "August", "Axel",
	"Benjamin", "Bennett", "Bernard", "Blake", "Boris", "Bradley", "Bram", "Brendan", "Bruce", "Bruno",
	"Caleb", "Calvin", "Carl", "Carlos", "Cedric", "Charles", "Christian", "Christopher", "Clarence", "Clark",
	"Claude", "Clayton", "Colin", "Conrad", "Constantine", "Cornelius", "Craig", "Cyrus", "Damian", "Daniel",
	"Darius", "David", "Declan", "Denis", "Derek", "Desmond", "Devin", "Dorian", "Douglas", "Duncan",
	"Edgar", "Edmund", "Edward", "Edwin", "Elias", "Elijah", "Elliot", "Emil", "Emilio", "Emmanuel",
	"Eric", "Ernest", "Ethan", "Eugene", "Evan", "Everett", "Ezra", "Fabian", "Felix", "Ferdinand",
	"Francis", "Frank", "Franklin", "Frederick", "Gabriel", "Gareth", "Garrett", "Gavin", "Geoffrey", "George",
	"Gerald", "Gideon", "Gilbert", "Gordon", "Graham", "Grant", "Gregory", "Gustav", "Hadrian", "Harold",
	"Harrison", "Harvey", "Hector", "Heinrich", "Henry", "Herbert", "Herman", "Howard", "Hugh", "Hugo",
	"Ian", "Ibrahim", "Igor", "Isaac", "Isaiah", "Ivan", "Jacob", "James", "Jared", "Jason",
	"Jasper", "Javier", "Jean", "Jeffrey", "Jeremiah", "Jeremy", "Jerome", "Jesse", "Joachim", "Joel",
	"Johan", "Johannes", "John", "Jonas", "Jonathan", "Jordan", "Jorge", "Josef", "Joseph", "Joshua",
	"Josiah", "Julian", "Julius", "Justin", "Kai", "Karl", "Kaspar", "Keith", "Kenneth", "Kent",
	"Kieran", "Killian", "Klaus", "Kobe", "Konrad", "Kristian", "Kurt", "Kyle", "Lachlan", "Lamar",
	"Lance", "Landon", "Lars", "Laurence", "Lawrence", "Lazarus", "Leander", "Leo", "Leon", "Leonard",
	"Leonardo", "Leopold", "Lester", "Levi", "Lewis", "Liam", "Linus", "Lionel", "Lloyd", "Logan",
	"Loren", "Lorenzo", "Louis", "Lucas", "Lucian", "Lucius", "Ludwig", "Luis", "Lukas", "Luke",
	"Luther", "Lyle", "Malcolm", "Malik", "Manuel", "Marc", "Marcel", "Marco", "Marcus", "Marek",
	"Mario", "Marius", "Mark", "Marshall", "Martin", "Marvin", "Mason", "Mateo", "Mathew", "Mathias",
	"Matteo", "Matthew", "Matthias", "Maurice", "Max", "Maxim", "Maximilian", "Maxwell", "Melvin", "Micah",
	"Michael", "Michal", "Miguel", "Mikhail", "Milan", "Miles", "Milo", "Milton", "Mitchell", "Mohamed",
	"Mohammad", "Mohammed", "Morgan", "Morris", "Moses", "Muhammad", "Murray", "Mustafa", "Myles", "Nadia",
	"Nolan", "Norman", "Odin", "Oliver", "Omar", "Orion", "Orlando", "Oscar", "Oskar", "Oswald",
	"Otis", "Otto", "Owen", "Pablo", "Pascal", "Patrick", "Paul", "Pedro", "Percival", "Peter",
	"Philip", "Phillip", "Pierre", "Piotr", "Porter", "Preston", "Quentin", "Quincy", "Rafael", "Rainer",
	"Ralph", "Rami", "Ramon", "Randall", "Randolph", "Raphael", "Rashid", "Raul", "Raymond", "Reece",
	"Reed", "Reginald", "Reid", "Remy", "Rene", "Reuben", "Rex", "Reynaldo", "Richard", "Riley",
	"Robert", "Roberto", "Robin", "Roderick", "Rodney", "Rodrigo", "Roger", "Roland", "Roman", "Romeo",
	"Ronald", "Ronan", "Rory", "Ross", "Rowan", "Roy", "Ruben", "Rudolf", "Rufus", "Rupert",
	"Russell", "Ryan", "Salim", "Salvador", "Salvatore", "Sam", "Samir", "Samson", "Samuel", "Sander",
	"Santiago", "Saul", "Scott", "Sean", "Sebastian", "Sergei", "Sergio", "Seth", "Shane", "Shaun",
	"Shawn", "Sidney", "Silas", "Simeon", "Simon", "Solomon", "Soren", "Spencer", "Stanislav", "Stanley",
	"Stefan", "Stephan", "Stephen", "Sterling", "Steve", "Steven", "Stewart", "Stuart", "Sven", "Sylvester",
	"Tariq", "Tate", "Taylor", "Terence", "Terrance", "Terrell", "Thaddeus", "Theo", "Theodore", "Thomas",
	"Thor", "Tiberius", "Timothy", "Titus", "Tobias", "Toby", "Tomas", "Tomasz", "Tommy", "Tony",
	"Travis", "Trent", "Trevor", "Tristan", "Troy", "Tucker", "Tyler", "Ulysses", "Uriel", "Vadim",
	"Valentin", "Valerian", "Vance", "Vaughn", "Vernon", "Victor", "Viktor", "Vincent", "Vincenzo", "Virgil",
	"Vitaly", "Vladimir", "Wade", "Wallace", "Walter", "Warren", "Wayne", "Wendell", "Wesley", "Weston",
	"Wilbur", "Wilfred", "Wilhelm", "Willard", "William", "Willis", "Wilson", "Winston", "Wolfgang", "Wyatt",
	"Xander", "Xavier", "Yakov", "Yannick", "Yosef", "Yuri", "Yusuf", "Zachary", "Zane", "Zoran",
}

-- Strictly append-only female first names (400 entries)
PoliticalNames.FIRST_NAMES_F = {
	"Abigail", "Ada", "Adelaide", "Adele", "Adriana", "Agnes", "Aileen", "Alana", "Alexandra", "Alice",
	"Alicia", "Alina", "Alison", "Alma", "Amara", "Amelia", "Amelie", "Anastasia", "Andrea", "Angela",
	"Anika", "Anita", "Anna", "Annabel", "Anne", "Annette", "Antonia", "Ariana", "Astrid", "Audrey",
	"Aurelia", "Aurora", "Beatrice", "Belinda", "Bernadette", "Bethany", "Bianca", "Brenda", "Bridget", "Camila",
	"Camille", "Carla", "Carmen", "Caroline", "Cassandra", "Catherine", "Cecilia", "Celeste", "Charlotte", "Chloe",
	"Christina", "Christine", "Claire", "Clara", "Clarissa", "Claudia", "Colette", "Constance", "Cora", "Cordelia",
	"Corinne", "Cynthia", "Daria", "Deborah", "Delia", "Denise", "Diana", "Diane", "Dinah", "Dolores",
	"Dominique", "Doris", "Dorothea", "Edith", "Eleanor", "Elena", "Eliana", "Elisa", "Elisabeth", "Eliza",
	"Elizabeth", "Ella", "Ellen", "Eloise", "Elsa", "Emilia", "Emily", "Emma", "Erica", "Erika",
	"Erin", "Estelle", "Esther", "Ethel", "Eva", "Evelyn", "Faye", "Felicity", "Fiona", "Florence",
	"Frances", "Francesca", "Freya", "Gabriela", "Gabrielle", "Gemma", "Genevieve", "Georgia", "Geraldine", "Gillian",
	"Gloria", "Grace", "Greta", "Gwendolyn", "Hannah", "Harriet", "Hazel", "Heather", "Helen", "Helena",
	"Helene", "Henrietta", "Hilda", "Holly", "Hope", "Ida", "Ilona", "Imogen", "Ines", "Ingrid",
	"Irene", "Iris", "Isabel", "Isabella", "Isabelle", "Isadora", "Isolde", "Ivana", "Jacqueline", "Jade",
	"Jana", "Jane", "Janet", "Janice", "Janine", "Jasmine", "Jean", "Jeanette", "Jeanne", "Jemima",
	"Jenna", "Jennifer", "Jenny", "Jessica", "Jessie", "Jillian", "Joan", "Joanna", "Joanne", "Jocelyn",
	"Johanna", "Jolene", "Jordan", "Josephine", "Joy", "Joyce", "Judith", "Julia", "Juliana", "Julianna",
	"Julie", "Juliet", "Juliette", "June", "Justine", "Kaitlyn", "Karen", "Karin", "Karina", "Karla",
	"Katarina", "Kate", "Katerina", "Katherine", "Kathleen", "Kathryn", "Katia", "Katie", "Katrina", "Kay",
	"Kayla", "Keira", "Kelly", "Kendra", "Kerry", "Kim", "Kimberly", "Kira", "Kirsten", "Klara",
	"Krista", "Kristen", "Kristin", "Kristina", "Kylie", "Lana", "Lara", "Larissa", "Laura", "Lauren",
	"Laurel", "Lavinia", "Layla", "Lea", "Leah", "Leila", "Lena", "Leona", "Leonora", "Leslie",
	"Leticia", "Lidia", "Lila", "Lilian", "Liliana", "Lillian", "Lily", "Lina", "Linda", "Lindsay",
	"Linnea", "Lisa", "Livia", "Lois", "Lola", "Lorena", "Loretta", "Lori", "Lorraine", "Louisa",
	"Louise", "Lucia", "Luciana", "Lucille", "Lucy", "Ludmila", "Luisa", "Luna", "Lydia", "Lynda",
	"Lynn", "Lynne", "Mabel", "Madeline", "Madelyn", "Madison", "Mae", "Maeve", "Magdalena", "Maggie",
	"Maia", "Maisie", "Maja", "Malika", "Mandy", "Manon", "Mara", "Marcella", "Marcia", "Margaret",
	"Margarita", "Margaux", "Margot", "Marguerite", "Maria", "Mariam", "Marian", "Mariana", "Marianne", "Marie",
	"Marilyn", "Marina", "Marion", "Marisa", "Marisol", "Marissa", "Marjorie", "Marlene", "Marsha", "Marta",
	"Martha", "Martina", "Mary", "Maryam", "Matilda", "Maureen", "Mavis", "Maxine", "Maya", "Mayra",
	"Megan", "Melanie", "Melinda", "Melissa", "Melody", "Mercedes", "Meredith", "Mia", "Michaela", "Michele",
	"Michelle", "Mila", "Mildred", "Milena", "Millicent", "Mina", "Minerva", "Mira", "Miranda", "Miriam",
	"Moira", "Molly", "Mona", "Monica", "Monika", "Monique", "Morgan", "Muriel", "Myra", "Nadia",
	"Nadine", "Nancy", "Naomi", "Natalia", "Natalie", "Natasha", "Nell", "Nellie", "Niamh", "Nichole",
	"Nicola", "Nicole", "Nicolette", "Nina", "Noelle", "Noemi", "Nora", "Norah", "Noreen", "Norma",
	"Nuria", "Octavia", "Odette", "Olga", "Olive", "Olivia", "Opal", "Ophelia", "Orla", "Paige",
	"Paloma", "Pamela", "Paola", "Patricia", "Paula", "Paulette", "Paulina", "Pauline", "Pearl", "Penelope",
	"Penny", "Petra", "Philippa", "Phoebe", "Phyllis", "Pia", "Pilar", "Polly", "Poppy", "Portia",
	"Priscilla", "Priya", "Rachel", "Rachelle", "Ramona", "Rania", "Raquel", "Rebecca", "Rebekah", "Regina",
	"Renata", "Rene", "Renee", "Rhiannon", "Rhoda", "Rhonda", "Ria", "Rita", "Roberta", "Robin",
	"Robyn", "Rochelle", "Rocio", "Rosa", "Rosalie", "Rosalind", "Rosalyn", "Rosanna", "Rose", "Rosemary",
	"Rosie", "Rowan", "Rowena", "Roxanne", "Ruby", "Ruth", "Sabina", "Sabine", "Sabrina", "Sadia",
	"Sadie", "Salma", "Salome", "Samantha", "Samira", "Sandra", "Sandy", "Sara", "Sarah", "Sasha",
	"Saskia", "Savannah", "Scarlett", "Selena", "Selma", "Serena", "Serenity", "Shannon", "Sharon", "Sheila",
	"Shelby", "Shelley", "Sherry", "Sheryl", "Shirley", "Sian", "Sibyl", "Sidney", "Sienna", "Sigrid",
	"Silvia", "Simone", "Siobhan", "Sofia", "Sofie", "Sonia", "Sonja", "Sonya", "Sophia", "Sophie",
	"Stacey", "Stacy", "Stella", "Stephanie", "Sue", "Suki", "Summer", "Susan", "Susanna", "Susannah",
	"Susanne", "Suzanne", "Sybil", "Sybilla", "Sydney", "Sylvia", "Sylvie", "Tabitha", "Talia", "Tamara",
	"Tamsin", "Tania", "Tanya", "Tara", "Tatiana", "Tatum", "Teresa", "Tessa", "Thalia", "Thea",
	"Thelma", "Theodora", "Theresa", "Therese", "Tia", "Tiffany", "Tina", "Toni", "Tonia", "Tonya",
	"Tori", "Tracey", "Tracy", "Tricia", "Trisha", "Trudy", "Uma", "Ursula", "Valentina", "Valeria",
	"Valerie", "Vanessa", "Vera", "Veronica", "Victoria", "Viola", "Violet", "Virginia", "Vivian", "Vivienne",
	"Wanda", "Wendy", "Whitney", "Wilhelmina", "Willa", "Willow", "Wilma", "Winifred", "Winnie", "Xena",
	"Yael", "Yana", "Yasmin", "Yasmine", "Yelena", "Yolanda", "Yuki", "Yvette", "Yvonne", "Zara",
	"Zelda", "Zena", "Zoe", "Zoey", "Zora", "Zuzana",
}

-- Strictly append-only surnames (500 entries)
PoliticalNames.SURNAMES = {
	"Abbott", "Adams", "Adler", "Albrecht", "Alden", "Alexander", "Allen", "Alvarez", "Andersen", "Anderson",
	"Archer", "Armstrong", "Arnold", "Ashford", "Atkins", "Atwood", "Avery", "Baird", "Baker", "Baldwin",
	"Ballard", "Barker", "Barnes", "Barrett", "Barton", "Bauer", "Baxter", "Becker", "Bell", "Bennett",
	"Benson", "Berger", "Bishop", "Blackwood", "Blake", "Boone", "Bowman", "Boyd", "Bradley", "Bramwell",
	"Brandt", "Brennan", "Brewer", "Briggs", "Brooks", "Brown", "Bryant", "Buchanan", "Burke", "Burns",
	"Burton", "Butler", "Byrne", "Caldwell", "Callahan", "Cameron", "Campbell", "Carlson", "Carpenter", "Carr",
	"Carroll", "Carter", "Carver", "Castellano", "Castillo", "Chambers", "Chandler", "Chang", "Chapman", "Chase",
	"Chen", "Christensen", "Clark", "Clarke", "Clayton", "Clements", "Clifford", "Cobb", "Cochran", "Cole",
	"Coleman", "Collier", "Collins", "Compton", "Conner", "Connors", "Conrad", "Cook", "Cooper", "Copeland",
	"Corbin", "Cortez", "Costello", "Crawford", "Cross", "Crowley", "Cruz", "Cunningham", "Curran", "Curtis",
	"Dalton", "Daniels", "Davenport", "Davidson", "Davis", "Dawson", "Day", "Dean", "Delgado", "Demir",
	"Dennis", "Diaz", "Dickson", "Dillon", "Dixon", "Donovan", "Douglas", "Doyle", "Drake", "Drummond",
	"Duarte", "Duncan", "Dunn", "Dupont", "Durham", "Dyer", "Eaton", "Edwards", "Eisenberg", "Elliott",
	"Ellis", "Ellison", "Emerson", "Engel", "English", "Erickson", "Escobar", "Espinoza", "Estes", "Estrada",
	"Evans", "Everett", "Faber", "Falk", "Farley", "Farmer", "Farrell", "Faulkner", "Fawcett", "Fedorov",
	"Feldman", "Ferguson", "Fernandez", "Ferrara", "Ferrari", "Ferreira", "Ferris", "Fields", "Figueroa", "Finch",
	"Finley", "Fischer", "Fisher", "Fitzgerald", "Fleming", "Fletcher", "Flores", "Flowers", "Floyd", "Flynn",
	"Foley", "Fontaine", "Forbes", "Ford", "Foreman", "Forrest", "Forster", "Foster", "Fowler", "Fox",
	"Francis", "Franco", "Frank", "Franklin", "Fraser", "Frazier", "Frederick", "Freeman", "French", "Friedman",
	"Frost", "Fry", "Fuentes", "Fuller", "Fulton", "Gable", "Gabriel", "Gaines", "Gallagher", "Gallegos",
	"Galloway", "Gamble", "Garcia", "Gardner", "Garner", "Garrett", "Garrison", "Garza", "Gates", "Gauthier",
	"Geiger", "Gentry", "George", "Gibbons", "Gibbs", "Gibson", "Gilbert", "Giles", "Gill", "Gillespie",
	"Gilliam", "Gilmore", "Girard", "Glass", "Glenn", "Glover", "Goddard", "Godfrey", "Goebel", "Golden",
	"Goldman", "Goldstein", "Gomez", "Gonzales", "Gonzalez", "Good", "Goodman", "Goodwin", "Gordon", "Gorman",
	"Gould", "Grace", "Gracie", "Grady", "Graham", "Grant", "Graves", "Gray", "Green", "Greene",
	"Greenwood", "Greer", "Gregory", "Griffin", "Griffith", "Grimes", "Gross", "Grove", "Grover", "Gruber",
	"Guerra", "Guerrero", "Gunn", "Gupta", "Gustafsson", "Guthrie", "Gutierrez", "Guzman", "Haas", "Hackett",
	"Hadley", "Hagan", "Hagen", "Hahn", "Haight", "Haines", "Hale", "Haley", "Hall", "Halliday",
	"Halvorsen", "Hamilton", "Hamlin", "Hammond", "Hampton", "Hancock", "Hand", "Hanley", "Hanna", "Hannah",
	"Hansen", "Hanson", "Harden", "Hardin", "Harding", "Hardy", "Hargreaves", "Harkins", "Harlan", "Harley",
	"Harlow", "Harmon", "Harper", "Harrington", "Harris", "Harrison", "Hart", "Hartman", "Hartmann", "Harvey",
	"Haskell", "Hastings", "Hatch", "Hatcher", "Hatfield", "Hathaway", "Hauser", "Hawkins", "Hawley", "Hawthorne",
	"Hay", "Hayden", "Hayes", "Haynes", "Hays", "Hayward", "Head", "Healey", "Healy", "Heath",
	"Hebert", "Hedges", "Heine", "Heller", "Helms", "Henderson", "Hendricks", "Hendrix", "Henley", "Hennessey",
	"Henriksson", "Henry", "Hensley", "Henson", "Herbert", "Herman", "Hermann", "Hernandez", "Herndon", "Herrera",
	"Herring", "Hersey", "Hess", "Hester", "Hewitt", "Hickey", "Hickman", "Hicks", "Higgins", "High",
	"Hightower", "Hill", "Hilliard", "Hilton", "Hines", "Hinkle", "Hinman", "Hinton", "Hirsch", "Hitchcock",
	"Ho", "Hobbs", "Hodge", "Hodges", "Hodgson", "Hoffman", "Hoffmann", "Hogan", "Holbrook", "Holcomb",
	"Holden", "Holder", "Holland", "Holley", "Holliday", "Hollis", "Holloway", "Holm", "Holman", "Holmes",
	"Holt", "Holton", "Hood", "Hooker", "Hooper", "Hoover", "Hope", "Hopkins", "Hopper", "Horn",
	"Horne", "Horner", "Horowitz", "Horton", "Hoskins", "Hough", "Houghton", "House", "Houston", "Howard",
	"Howe", "Howell", "Howes", "Hoyt", "Hsu", "Huang", "Hubbard", "Huber", "Huddleston", "Hudson",
	"Huerta", "Huff", "Huffman", "Hughes", "Hull", "Humphrey", "Humphreys", "Hunt", "Hunter", "Huntington",
	"Hurd", "Hurley", "Hurst", "Hussein", "Huston", "Hutchins", "Hutchinson", "Hutton", "Hyatt", "Hyde",
	"Ibarra", "Ibrahim", "Ingram", "Inman", "Irons", "Irvin", "Irvine", "Irving", "Irwin", "Isaac",
	"Isaacs", "Ishikawa", "Ivanov", "Iversen", "Iverson", "Ivey", "Jackman", "Jackson", "Jacobs", "Jacobsen",
	"Jacobson", "Jaeger", "Jahn", "James", "Jameson", "Jamieson", "Jansen", "Janssen", "Jarrett", "Jarvis",
	"Jefferson", "Jeffries", "Jenkins", "Jennings", "Jensen", "Jenson", "Jimenez", "Johansen", "Johansson", "John",
	"Johns", "Johnson", "Johnston", "Joiner", "Jolley", "Jonas", "Jones", "Jordan", "Jorgensen", "Joseph",
	"Joyce", "Joyner", "Juarez", "Judd", "Judge", "Julian", "Jung", "Justice", "Kaczmarek", "Kahn",
}

-- Office titles keyed by govModel and tier.
-- Gendered entries use { [0] = maleTitle, [1] = femaleTitle }.
PoliticalNames.OFFICE_TITLES = {
	FEDERAL_REPUBLIC = {
		MAJOR_EXEC     = "President",
		MAJOR_BODY     = "Senator",
		MINOR_GOV      = "Governor",
		COLONIAL_GOV   = "Colonial Governor",
		SYSTEM_REP     = "Representative",
		PLANET_COUNCIL = "Council Chair",
		PORT_DIRECTOR  = "Port Director",
		HEIR           = "Vice President",
		CANDIDATE      = "Candidate",
	},
	PARLIAMENTARY = {
		MAJOR_EXEC     = "Prime Minister",
		MAJOR_BODY     = "MP",
		MINOR_GOV      = "Regional Premier",
		COLONIAL_GOV   = "Colonial Commissioner",
		SYSTEM_REP     = "Constituency MP",
		PLANET_COUNCIL = "Municipal Provost",
		PORT_DIRECTOR  = "Harbor Master",
		HEIR           = "Deputy PM",
		CANDIDATE      = "Party Leader",
	},
	CORPORATE = {
		MAJOR_EXEC     = "Chief Executive",
		MAJOR_BODY     = "Board Director",
		MINOR_GOV      = "Division VP",
		COLONIAL_GOV   = "Site Administrator",
		SYSTEM_REP     = "Sector Factor",
		PLANET_COUNCIL = "Operations Lead",
		PORT_DIRECTOR  = "Port Comptroller",
		HEIR           = "COO",
		CANDIDATE      = "Board Nominee",
	},
	MILITARY_JUNTA = {
		MAJOR_EXEC     = "Supreme Marshal",
		MAJOR_BODY     = "High Councilor",
		MINOR_GOV      = "Sector Commandant",
		COLONIAL_GOV   = "Garrison Governor",
		SYSTEM_REP     = "District Provost",
		PLANET_COUNCIL = "Civic Warden",
		PORT_DIRECTOR  = "Port Commander",
		HEIR           = "Vice Marshal",
		CANDIDATE      = "Junta Contender",
	},
	MONARCHY = {
		MAJOR_EXEC     = { [0] = "Emperor", [1] = "Empress" },
		MAJOR_BODY     = "Privy Councilor",
		MINOR_GOV      = { [0] = "Duke", [1] = "Duchess" },
		COLONIAL_GOV   = { [0] = "Viceroy", [1] = "Vicereine" },
		SYSTEM_REP     = { [0] = "Baron", [1] = "Baroness" },
		PLANET_COUNCIL = "Magistrate",
		PORT_DIRECTOR  = "Royal Port Reeve",
		HEIR           = { [0] = "Crown Prince", [1] = "Crown Princess" },
		CANDIDATE      = "Claimant",
	},
	TECHNOCRACY = {
		MAJOR_EXEC     = "Director-General",
		MAJOR_BODY     = "Academician",
		MINOR_GOV      = "Regional Commissar",
		COLONIAL_GOV   = "Expedition Lead",
		SYSTEM_REP     = "Planning Delegate",
		PLANET_COUNCIL = "Habitat Coordinator",
		PORT_DIRECTOR  = "Logistics Director",
		HEIR           = "First Deputy",
		CANDIDATE      = "Congress Nominee",
	},
	WARLORD = {
		MAJOR_EXEC     = "Syndicate Boss",
		MAJOR_BODY     = "War Captain",
		MINOR_GOV      = "Sector Warlord",
		COLONIAL_GOV   = "Enforcer Chief",
		SYSTEM_REP     = "Cartel Boss",
		PLANET_COUNCIL = "Dock Boss",
		PORT_DIRECTOR  = "Port Boss",
		HEIR           = "Underboss",
		CANDIDATE      = "Challenger",
	},
}

-- Append-only health traits (1..6)
PoliticalNames.HEALTH_TRAITS = {
	{ id = 1, name = "Robust",            minLife = 80, maxLife = 96, earlyRisk = false },
	{ id = 2, name = "Steady",            minLife = 74, maxLife = 89, earlyRisk = false },
	{ id = 3, name = "Frail",             minLife = 62, maxLife = 75, earlyRisk = true  },
	{ id = 4, name = "Chronic Cardiac",   minLife = 56, maxLife = 71, earlyRisk = true  },
	{ id = 5, name = "Radiation-Scarred", minLife = 54, maxLife = 69, earlyRisk = true  },
	{ id = 6, name = "Stress-Worn",       minLife = 60, maxLife = 74, earlyRisk = true  },
}

-- Append-only strength traits (1..10)
PoliticalNames.STRENGTH_TRAITS = {
	{ id = 1,  name = "Logistics Architect",   summary = "Streamlines frontier staging and orbital supply.",   mods = { stagingSpeed = 0.20, strainDecay = 0.10 } },
	{ id = 2,  name = "Iron-Fisted",           summary = "Suppresses piracy and dissent with strict patrols.",  mods = { piracyMod = -0.30, fearMaskBonus = 8 } },
	{ id = 3,  name = "Fiscal Disciplinarian", summary = "Maintains balanced ledgers and steady markets.",     mods = { taxEfficiency = 0.10, isxDrift = 0.05 } },
	{ id = 4,  name = "Frontier Visionary",    summary = "Champions outward expansion and survey charters.",   mods = { expansionBias = 0.25, frontierTrust = 8 } },
	{ id = 5,  name = "Trade Broker",          summary = "Opens tariff corridors and calms merchant blocs.",   mods = { tradeVolume = 0.15, merchantApproval = 10 } },
	{ id = 6,  name = "Civic Unifier",         summary = "Bridges legislative factions during crises.",        mods = { whipBonus = 8, sentimentFloor = 6 } },
	{ id = 7,  name = "Naval Strategist",      summary = "Coordinates border garrisons and fleet readiness.",  mods = { militaryKey = 10, defenseReadiness = 0.20 } },
	{ id = 8,  name = "Crisis Manager",        summary = "Rapidly mobilizes relief during famines/outbreaks.", mods = { crisisRelief = 0.25, civilDamping = 0.15 } },
	{ id = 9,  name = "Research Patron",       summary = "Directs funding toward deep-space science hubs.",    mods = { scienceBias = 0.25, techTrust = 6 } },
	{ id = 10, name = "Populist Orator",       summary = "Rallies public confidence on InterCast broadcasts.", mods = { approvalBonus = 12, turnoutBoost = 0.08 } },
}

-- Append-only flaw traits (1..8)
PoliticalNames.FLAW_TRAITS = {
	{ id = 1, name = "Populist Spender",     summary = "Over-promises subsidies, raising long-term tax pressure.", mods = { taxPressure = 0.10, approvalBonus = 5 } },
	{ id = 2, name = "Paranoid Centralizer", summary = "Alienates local governors and regional houses.",          mods = { autonomyFriction = 10, loyaltyDrain = 4 } },
	{ id = 3, name = "Cartel Entangled",     summary = "Vulnerable to energy/corporate lobbying scandals.",       mods = { exposureMult = 1.35, scandalVuln = 10 } },
	{ id = 4, name = "Bureaucratic Rigid",   summary = "Slows emergency directives and crisis responses.",        mods = { stagingSpeed = -0.15, whipPenalty = 5 } },
	{ id = 5, name = "Hawkish Impulsive",    summary = "Escalates border friction into costly standoffs.",        mods = { warBias = 0.20, civilStrainRate = 0.10 } },
	{ id = 6, name = "Out-of-Touch Elitist", summary = "Underestimates miner and frontier turnout surges.",       mods = { frontierPenalty = -10, shyError = 6 } },
	{ id = 7, name = "Scandal Prone",        summary = "Attracts investigative leaks during tight votes.",        mods = { exposureMult = 1.50, scandalPenalty = 8 } },
	{ id = 8, name = "Coalition Fracturer",  summary = "Struggles to hold junior partners in line.",              mods = { whipBonus = -8, walkoutRisk = 0.15 } },
}

-- Hidden motive codes (never exposed directly in player-facing UI)
PoliticalNames.HIDDEN_MOTIVES = {
	[0] = { id = 0, key = "NONE",               label = "None" },
	[1] = { id = 1, key = "ENERGY_CARTEL",      label = "Energy Cartel Backed",     axis = "fuel" },
	[2] = { id = 2, key = "WAR_PROFITEER",      label = "War Profiteer",            axis = "defense" },
	[3] = { id = 3, key = "TAX_SKIMMER",        label = "Tax & Tariff Skimmer",     axis = "tax" },
	[4] = { id = 4, key = "POWER_CONSOLIDATOR", label = "Executive Consolidator",   axis = "civil" },
}

-- Pure Lua 5.2 deterministic 31-bit integer hash
function PoliticalNames.HashSeed(str)
	local s = tostring(str or "")
	local h = 5381
	for i = 1, #s do
		h = (h * 33 + string.byte(s, i)) % 2147483647
	end
	if h <= 0 then h = 1 end
	return h
end

-- Fallback deterministic LCG when running outside Pioneer C++ Rand
local function makeFallbackRand(seedInt)
	local state = (math.floor(tonumber(seedInt) or 1) % 2147483647)
	if state <= 0 then state = 1 end
	local r = {}
	function r:Number(a, b)
		state = (state * 48271) % 2147483647
		local u = state / 2147483647.0
		if a == nil then return u end
		if b == nil then return u * a end
		return a + u * (b - a)
	end
	function r:Integer(a, b)
		if b == nil then
			b = a
			a = 0
		end
		if b <= a then return a end
		local span = b - a + 1
		state = (state * 48271) % 2147483647
		return a + (state % span)
	end
	return r
end

function PoliticalNames.NewRand(seedVal)
	local seedInt = (type(seedVal) == "number") and math.floor(math.abs(seedVal)) or PoliticalNames.HashSeed(seedVal)
	if seedInt <= 0 then seedInt = 1 end
	if okRand and Rand and Rand.New then
		return Rand.New(seedInt)
	end
	return makeFallbackRand(seedInt)
end

-- Arithmetic bit-packing for Lua 5.2 compatibility:
-- s1 in 1..31, s2 in 1..31, flaw in 1..31
function PoliticalNames.PackTraits(s1, s2, flaw)
	return (s1 or 1) + (s2 or 2) * 32 + (flaw or 1) * 1024
end

function PoliticalNames.UnpackTraits(packed)
	local p = math.floor(tonumber(packed) or 0)
	if p <= 0 then return 1, 2, 1 end
	local s1 = p % 32
	local rem = math.floor(p / 32)
	local s2 = rem % 32
	local flaw = math.floor(rem / 32)
	if s1 < 1 then s1 = 1 end
	if s2 < 1 then s2 = 2 end
	if flaw < 1 then flaw = 1 end
	return s1, s2, flaw
end

-- Deterministic lazy resolver for any office at Layers 1-5
-- Untouched offices store 0 bytes in save JSON and resolve identically from (seedKey, bodyIndex, officeSlot, successionGen).
function PoliticalNames.ResolveOfficial(opts)
	opts = opts or {}
	local seedKey = tostring(opts.seedKey or "0,0,0,0")
	local bodyIndex = tonumber(opts.bodyIndex) or 0
	local officeSlot = tostring(opts.officeSlot or "SYSTEM_REP")
	local successionGen = tonumber(opts.successionGen) or 0
	local termStartYear = math.floor(tonumber(opts.termStartYear) or 3200)
	local maxPartyId = math.max(1, math.floor(tonumber(opts.maxPartyId) or 2))

	local fullSeedStr = string.format("PM:%s:%d:%s:%d", seedKey, bodyIndex, officeSlot, successionGen)
	local rand = PoliticalNames.NewRand(fullSeedStr)

	local g = rand:Integer(0, 1)
	local firstTbl = (g == 1) and PoliticalNames.FIRST_NAMES_F or PoliticalNames.FIRST_NAMES_M
	local f = rand:Integer(1, #firstTbl)
	local l = opts.dynastySurnameIdx and math.floor(opts.dynastySurnameIdx) or rand:Integer(1, #PoliticalNames.SURNAMES)
	if l < 1 or l > #PoliticalNames.SURNAMES then
		l = ((l - 1) % #PoliticalNames.SURNAMES) + 1
	end

	local minAge = (officeSlot == "HEIR") and 19 or 34
	local maxAge = (officeSlot == "HEIR") and 35 or 60
	local ageAtStart = rand:Integer(minAge, maxAge)
	local birthYear = termStartYear - ageAtStart

	-- Health trait weighted toward Robust/Steady (~70%) vs chronic/early risk (~30%)
	local hRoll = rand:Integer(1, 100)
	local healthIdx
	if hRoll <= 35 then
		healthIdx = 1
	elseif hRoll <= 72 then
		healthIdx = 2
	else
		healthIdx = rand:Integer(3, #PoliticalNames.HEALTH_TRAITS)
	end
	local hDef = PoliticalNames.HEALTH_TRAITS[healthIdx]
	local lifeSpan = rand:Integer(hDef.minLife, hDef.maxLife)
	local deathYear = birthYear + lifeSpan
	if deathYear < termStartYear + 2 then
		deathYear = termStartYear + rand:Integer(2, 6)
	end

	local nStr = #PoliticalNames.STRENGTH_TRAITS
	local s1 = rand:Integer(1, nStr)
	local s2 = rand:Integer(1, nStr - 1)
	if s2 >= s1 then s2 = s2 + 1 end
	local flaw = rand:Integer(1, #PoliticalNames.FLAW_TRAITS)
	local traits = PoliticalNames.PackTraits(s1, s2, flaw)

	local affil = opts.forcedAffil and math.floor(opts.forcedAffil) or rand:Integer(1, maxPartyId)

	-- Sincerity / Hidden Motive distribution: ~65% True Believer, ~22% Pragmatist, ~13% Duplicitous
	local mRoll = rand:Integer(1, 100)
	local integrity
	local hiddenMotive = 0
	if mRoll <= 65 then
		integrity = rand:Integer(68, 98)
		hiddenMotive = 0
	elseif mRoll <= 87 then
		integrity = rand:Integer(38, 64)
		hiddenMotive = (rand:Integer(1, 100) <= 35) and rand:Integer(1, 4) or 0
	else
		integrity = rand:Integer(8, 34)
		hiddenMotive = rand:Integer(1, 4)
	end

	return {
		f = f,
		l = l,
		g = g,
		birthYear = birthYear,
		deathYear = deathYear,
		health = healthIdx,
		traits = traits,
		affil = affil,
		integrity = integrity,
		hiddenMotive = hiddenMotive,
	}
end

function PoliticalNames.FormatName(rec)
	if not rec then return "Vacant" end
	local firstTbl = (rec.g == 1) and PoliticalNames.FIRST_NAMES_F or PoliticalNames.FIRST_NAMES_M
	local first = firstTbl[rec.f] or firstTbl[1] or "Alex"
	local last = PoliticalNames.SURNAMES[rec.l] or PoliticalNames.SURNAMES[1] or "Vance"
	return first .. " " .. last
end

function PoliticalNames.GetTitle(govModel, tier, gender)
	local modelTbl = PoliticalNames.OFFICE_TITLES[govModel or "FEDERAL_REPUBLIC"] or PoliticalNames.OFFICE_TITLES.FEDERAL_REPUBLIC
	local entry = modelTbl[tier or "MAJOR_EXEC"] or "Leader"
	if type(entry) == "table" then
		return entry[gender == 1 and 1 or 0] or entry[0] or "Leader"
	end
	return entry
end

function PoliticalNames.GetFullTitleName(rec, govModel, tier)
	if not rec then return "Vacant" end
	return PoliticalNames.GetTitle(govModel, tier, rec.g) .. " " .. PoliticalNames.FormatName(rec)
end

function PoliticalNames.GetTraitInfo(rec)
	if not rec or not rec.traits then
		return {
			strengths = { PoliticalNames.STRENGTH_TRAITS[1], PoliticalNames.STRENGTH_TRAITS[2] },
			flaw = PoliticalNames.FLAW_TRAITS[1],
		}
	end
	local s1, s2, flaw = PoliticalNames.UnpackTraits(rec.traits)
	return {
		strengths = {
			PoliticalNames.STRENGTH_TRAITS[s1] or PoliticalNames.STRENGTH_TRAITS[1],
			PoliticalNames.STRENGTH_TRAITS[s2] or PoliticalNames.STRENGTH_TRAITS[2],
		},
		flaw = PoliticalNames.FLAW_TRAITS[flaw] or PoliticalNames.FLAW_TRAITS[1],
	}
end

function PoliticalNames.GetHealthTraitName(healthIdx)
	local h = PoliticalNames.HEALTH_TRAITS[healthIdx or 1]
	return h and h.name or "Steady"
end

function PoliticalNames.GetSincerityTier(rec)
	local integ = (rec and rec.integrity) or 75
	if integ >= 65 then return "TRUE_BELIEVER" end
	if integ >= 35 then return "PRAGMATIST" end
	return "DUPLICITOUS"
end

function PoliticalNames.GetHiddenMotiveDef(motiveIdx)
	return PoliticalNames.HIDDEN_MOTIVES[motiveIdx or 0] or PoliticalNames.HIDDEN_MOTIVES[0]
end

return PoliticalNames
